import {
  createNetHost,
  createHiddenTickDriver,
} from "../../packages/net_web/web/bridge";

type Program = {
  memory: WebAssembly.Memory;
  __wasm_call_ctors?(): void;
  sausage_start(game: number, guest: number): bigint;
  sausage_tick(handle: bigint, now: number): number;
  sausage_rejoin(handle: bigint): void;
  sausage_terminal(dial: number): number;
  sausage_stop(handle: bigint): void;
};
async function start() {
  const query = new URLSearchParams(location.search);
  const game = query.has("game"),
    guest = query.has("room");
  const net = createNetHost({ rendezvousUrl: query.get("url")! });
  const memory = (): WebAssembly.Memory => wasm.memory;
  let random = 0;
  const module = await WebAssembly.compile(
    await (await fetch("net.wasm")).arrayBuffer(),
  );
  const wasm = (
    await WebAssembly.instantiate(module, {
      env: {
        ...net.imports(memory),
        sausage_web_random(at: number, n: number) {
          crypto.getRandomValues(
            new Uint8Array(memory().buffer, at, Number(n)),
          );
          random++;
        },
      },
    })
  ).exports as Program;
  wasm.__wasm_call_ctors?.();
  const handle = wasm.sausage_start(+game, +guest);
  if (!handle) throw Error("start failed");
  let frozen = false,
    value = 0,
    stopped = false,
    fault = "";
  const ticks: number[] = [];
  function tick(now: number, worker: boolean) {
    if (query.has("blocked") || stopped || frozen || fault || (!game && value))
      return;
    try {
      value = wasm.sausage_tick(handle, now);
      if (worker && ticks.length < 40000) ticks.push(now);
    } catch (e) {
      fault = String(e) + " " + (e as Error).stack;
    }
  }
  const stopTimer = createHiddenTickDriver((now) => tick(now, true));
  const visibleTimer = setInterval(() => {
    if (!document.hidden) tick(performance.now(), false);
  }, 1000 / 60);
  return {
    view: () => ({
      stats: net.stats()[0],
      value,
      fault,
      hidden: document.hidden,
      random,
    }),
    ticks,
    terminal: () => wasm.sausage_terminal(+guest),
    freeze: (pause: boolean) => {
      frozen = pause;
    },
    reconnect() {
      value = 0;
      wasm.sausage_rejoin(handle);
    },
    stop() {
      stopped = true;
      clearInterval(visibleTimer);
      stopTimer();
      wasm.sausage_stop(handle);
      net.close();
    },
  };
}
type Tab = Window & {
  page?: Awaited<ReturnType<typeof start>>;
  fault?: string;
};
const tabs: Tab[] = [];
function views() {
  return tabs.map((t) => (t.closed ? "closed" : (t.page?.view() ?? t.fault)));
}
async function wait(label: string, test: () => boolean, ms = 18000) {
  const end = performance.now() + ms;
  while (!test()) {
    if (
      performance.now() > end ||
      tabs.some((t) => !t.closed && (t.fault || t.page?.view().fault))
    )
      throw Error(label + " " + JSON.stringify(views()));
    await new Promise((r) => setTimeout(r, 30));
  }
}
async function tab(url: string, game: boolean, room = "", blocked = false) {
  const params = new URLSearchParams({ url });
  if (blocked) params.set("blocked", "1");
  if (game) params.set("game", "1");
  if (room) params.set("room", room);
  const t = window.open("/tab?" + params, "_blank") as Tab;
  if (!t) throw Error("tab blocked");
  tabs.push(t);
  await wait("start", () => !!t.page);
  return t.page!;
}
function clear() {
  for (const t of tabs.splice(0))
    if (!t.closed) {
      t.page?.stop();
      t.close();
    }
}
async function pair(url: string, relay: boolean) {
  const a = await tab(url, false);
  await wait("room", () => !!a.view().stats.room);
  const b = await tab(url, false, a.view().stats.room);
  await wait("contract", () => !!a.view().value && !!b.view().value, 32000);
  if (
    [a, b].some(
      (t) => t.view().value !== 1 || t.view().stats.relay_only !== relay,
    )
  )
    throw Error("contract " + JSON.stringify(views()));
  clear();
}
async function prove() {
  const { direct, blocked, turn, count } = await (
    await fetch("/config")
  ).json();
  await pair(direct, false);
  const listener = await tab(blocked, false);
  await wait("blocked room", () => !!listener.view().stats.room);
  const dialer = await tab(blocked, false, listener.view().stats.room, true);
  await wait("no relay", () =>
    [listener, dialer].every(
      (p) =>
        p.view().stats.relay_only && p.view().stats.state === "net.no_route",
    ),
  );
  if (listener.terminal() !== 1 || dialer.terminal() !== 1)
    throw Error("missing relay diagnostic");
  clear();

  if (turn) await pair(turn, true);
  const host = await tab(direct, true);
  await wait("game room", () => !!host.view().stats.room);
  const guests = await Promise.all(
    Array.from({ length: 7 }, () => tab(direct, true, host.view().stats.room)),
  );
  await wait(
    "sync",
    () =>
      host.view().stats.peers === 7 &&
      host.view().random > 0 &&
      guests.every(
        (g) =>
          g.view().value > 10 &&
          Math.abs(g.view().value - host.view().value) < 15,
      ),
  );
  await wait("background", () => host.view().hidden);
  host.ticks.length = 0;
  await wait(
    "worker",
    () => host.ticks.length > count,
    (count * 1000) / 60 + 5000,
  );
  // Count distinct 60 Hz slots within half a period of each ideal wakeup,
  // without charging subsequent on-time callbacks for a past skipped period.
  const first = host.ticks[0],
    period = 1000 / 60;
  const slots = new Set<number>();
  for (const now of host.ticks) {
    const slot = Math.round((now - first) / period);
    if (slot > 0 && slot <= count) slots.add(slot);
  }
  const percent = (100 * slots.size) / count;
  if (!host.view().hidden) throw Error("host returned to the foreground");
  if (percent < 99) throw Error("worker cadence " + percent);
  host.freeze(true);
  const before = host.view().value;
  await wait(
    "host away",
    () => guests.every((g) => g.view().value === 1),
    24000,
  );
  host.freeze(false);
  await wait("host resumed", () => host.view().value > before + 10);
  for (const guest of guests) guest.reconnect();
  await wait("ticket", () =>
    guests.every(
      (g) =>
        g.view().value > before + 5 &&
        Math.abs(g.view().value - host.view().value) < 15,
    ),
  );
  tabs[0].close();
  await wait(
    "discard",
    () =>
      tabs[0].closed &&
      guests.every(
        (g) => g.view().stats.state === "room_closed" && g.view().value === 2,
      ),
  );
  if (!guests.every((g) => g.terminal() === 2))
    throw Error("missing room_closed event");
  clear();
  return {
    ok: true,
    contract: [[], []],
    peers: 8,
    worker: { onTime: slots.size, count, percent },
    reconnected: 7,
    room_closed: 7,
    no_route: true,
    relay: !!turn,
  };
}
if (location.pathname === "/tab") {
  start()
    .then((p) => ((window as Tab).page = p))
    .catch((e) => ((window as Tab).fault = String(e) + " " + e.stack));
} else {
  const result = await prove().catch((e) => ({
    ok: false,
    error: String(e),
    stack: e.stack,
    views: views(),
  }));
  await fetch("/" + location.search.slice(1), {
    method: "POST",
    body: JSON.stringify(result),
  });
}
