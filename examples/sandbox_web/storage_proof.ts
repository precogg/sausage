import { optionalPacks } from "../../packages/web_host/web/packs";

// Only loaded by the loopback page of tools/web_storage_proof.ts. It opens the game in tabs of its own and closes them.
type Tab = Window & typeof globalThis & { run: any; failed?: string; sausage: any };
const token = new URLSearchParams(location.search).get("proof")!;
let stage = "open";
const check = (ok: unknown, message: string) => {
  if (!ok) throw Error(message);
};
const pause = (ms: number) => new Promise((done) => setTimeout(done, ms));
async function until(label: string, ready: () => unknown, ms = 20_000) {
  stage = label;
  const end = performance.now() + ms;
  while (!ready()) {
    if (performance.now() > end) throw Error(label + " timed out");
    await pause(20);
  }
}
/** What `sausage_probe` tells by these numbers. */
const FIELDS = { frames: 0, saves: 5, saved: 6, option: 7, optioned: 8, recovered: 9, extra: 10, pack: 11, generation: 12 };
const PENDING = 1,
  DONE = 2,
  FAILED = 3,
  UNAVAILABLE = 1,
  READABLE = 2;
const probe = (tab: Tab, field: keyof typeof FIELDS): number =>
  tab.run.program.sausage_probe(tab.run.handle, FIELDS[field]);
const codes = (tab: Tab): string[] => tab.sausage.stats().storage.problems.map((p: any) => p.code + " " + p.path);
const serve = (pack: string) => fetch("/" + token + "/pack/" + pack);

const done: string[] = [];
async function started(tab: Tab) {
  const ready = () => tab.failed || (tab.run && probe(tab, "frames") > 2 && tab.sausage.stats().storage);
  await until("start", ready, 10_000).catch((error) => {
    const { readyState, visibilityState } = tab.document;
    const seen = { readyState, visibilityState, run: !!tab.run, frames: tab.run && probe(tab, "frames"), stats: tab.sausage?.stats() };
    throw Error(error.message + " " + JSON.stringify(seen));
  });
  check(!tab.failed, "start: " + tab.failed);
  return tab;
}
function open() {
  return started(window.open("/game.html", "_blank") as Tab);
}
async function reload(tab: Tab) {
  (tab as any).old = true;
  tab.location.reload();
  await until("unload", () => !(tab as any).old);
  return started(tab);
}
async function close(tab: Tab) {
  tab.close();
  await until("close", () => tab.closed);
}
/** Presses a key and runs one tick at once, so that nothing that the browser does behind it can have ended yet. */
function press(tab: Tab, key: string) {
  tab.dispatchEvent(new tab.Event("focus"));
  for (const type of ["keydown", "keyup"])
    tab.dispatchEvent(new tab.KeyboardEvent(type, { code: "Key" + key.toUpperCase(), key }));
  tab.run.program.sausage_tick(tab.run.handle, tab.performance.now());
}
async function save(tab: Tab, ends: number) {
  press(tab, "k");
  const at = [probe(tab, "saved"), probe(tab, "optioned")];
  await until("save", () => probe(tab, "saved") !== PENDING && probe(tab, "optioned") !== PENDING);
  const got = [probe(tab, "saved"), probe(tab, "optioned")];
  check(got.join() === [ends, ends].join(), "save ended as " + got + ": " + codes(tab));
  check(!tab.sausage.stats().lastLog, tab.sausage.stats().lastLog);
  return at;
}
const holds = (tab: Tab, saves: number, option = saves) =>
  check(
    probe(tab, "saves") === saves && probe(tab, "option") === option,
    `holds ${probe(tab, "saves")} and ${probe(tab, "option")}, not ${saves} and ${option}`,
  );

type Entry = { bytes: Uint8Array; crc: number; whole: boolean };
/** The records themselves, past the game. `change` may put another in their place. */
function records(change?: (key: string, x: Entry) => Entry | undefined) {
  return new Promise<Record<string, string>>((resolve, reject) => {
    const request = indexedDB.open("sausage/sandbox_web");
    request.onerror = () => reject(request.error);
    request.onsuccess = () => {
      const db = request.result;
      const tx = db.transaction("files", "readwrite");
      const out: Record<string, string> = {};
      const cursor = tx.objectStore("files").openCursor();
      cursor.onsuccess = () => {
        const at = cursor.result;
        if (!at) return;
        const next = change?.(String(at.key), at.value);
        if (next) at.update(next);
        out[String(at.key)] = [...(next ?? at.value).bytes].join();
        at.continue();
      };
      tx.oncomplete = () => {
        db.close();
        resolve(out);
      };
      tx.onabort = () => reject(tx.error);
    };
  });
}
const same = (a: object, b: object) => JSON.stringify(a) === JSON.stringify(b);

async function persistence() {
  let tab = await open();
  holds(tab, 0);
  check(tab.sausage.storage().owner, "no owner: " + tab.sausage.storage().refusal);
  const at = await save(tab, DONE);
  check(at.join() === [PENDING, PENDING].join(), "told before the browser had it: " + at);
  await save(tab, DONE);
  await close(tab);
  tab = await open();
  holds(tab, 2);
  await reload(tab);
  holds(tab, 2);
  check(!codes(tab).length, "problems: " + codes(tab));
  // The file for the player has the bytes of the record. The click is caught, so that no file is written here.
  let file: Blob | undefined, name: string | undefined;
  const url = tab.URL.createObjectURL;
  tab.URL.createObjectURL = (x) => url.call(tab.URL, (file = x as Blob));
  tab.HTMLAnchorElement.prototype.click = function () {
    name = this.download;
  };
  press(tab, "e");
  await until("export", () => name);
  const bytes = new Uint8Array(await file!.arrayBuffer());
  check(name === "main.sav" && bytes.join() === (await records())["save/default/main"], "exported another file");
  await close(tab);
}
async function recovery() {
  // The primaries of both, one byte each. The backups have the save before.
  let hit = 0;
  await records((key, x) => {
    if (key.endsWith(".bak")) return;
    hit++;
    const bytes = x.bytes.slice();
    bytes[bytes.length - 1] ^= 1;
    return { ...x, bytes };
  });
  check(hit === 2, "records: " + hit);
  let tab = await open();
  holds(tab, 1);
  const told = codes(tab);
  check(
    probe(tab, "recovered") === 1 &&
      told.includes("web.storage_recovered default/main") &&
      told.includes("web.storage_recovered options.toml"),
    "recovery untold: " + told,
  );
  const good = await records();
  await save(tab, DONE);
  const after = await records();
  for (const key of ["save/default/main", "options"])
    check(after[key + ".bak"] === good[key + ".bak"], "a damaged record replaced the backup of " + key);
  await reload(tab);
  holds(tab, 2);
  check(probe(tab, "recovered") === 0 && !codes(tab).length, "still damaged: " + codes(tab));
  await close(tab);
  return told;
}
async function quota() {
  let tab = await open();
  const before = await records();
  const files = tab.IDBObjectStore.prototype;
  const put = files.put;
  let rotated = 0;
  // The backup goes in, and then there is no room: all of it has to be undone.
  files.put = function (value: any, key?: IDBValidKey) {
    if (String(key).endsWith(".bak")) {
      rotated++;
      return put.call(this, value, key);
    }
    throw new tab.DOMException("no room", "QuotaExceededError");
  };
  await save(tab, FAILED);
  const told = codes(tab);
  check(
    rotated === 2 &&
      told.includes("web.storage_full default/main") &&
      told.includes("web.storage_full options.toml"),
    "quota untold: " + rotated + " " + told,
  );
  check(same(before, await records()), "a refused write changed the records");
  files.put = put;
  await reload(tab);
  holds(tab, 2);
  await save(tab, DONE);
  await reload(tab);
  holds(tab, 3);
  await close(tab);
  return told;
}
async function tabs() {
  const first = await open();
  const second = await open();
  const state = second.sausage.storage();
  check(
    first.sausage.storage().owner && !state.owner && state.refusal.startsWith("SecondTab"),
    "both own the saves: " + JSON.stringify(state),
  );
  check(second.sausage.stats().storage.second, "second copy untold");
  await until("contested", () => first.sausage.storage().contested);
  holds(second, 3);
  const before = await records();
  await save(second, FAILED);
  const told = codes(second);
  check(told.includes("web.storage_busy default/main"), "conflict untold: " + told);
  check(same(before, await records()), "the second tab wrote");
  await save(first, DONE);
  holds(first, 4);
  await close(first);
  await until("handover", () => second.sausage.storage().refusal.startsWith("TabClosed"));
  // What it read is old by now, so it still may not write.
  const last = await records();
  await save(second, FAILED);
  check(same(last, await records()), "a stale tab wrote");
  await reload(second);
  holds(second, 4);
  check(second.sausage.storage().owner, "no owner after a reload");
  await save(second, DONE);
  holds(second, 5);
  await close(second);
  return told;
}
/** A save whose record is sound and whose contents are not, as the player may bring one. */
async function imports() {
  const main = "save/default/main";
  const tab = await open();
  holds(tab, 5);
  const good = (await records())[main];
  press(tab, "i");
  await until("import", () => probe(tab, "saved") !== PENDING);
  const bad = await records();
  check(probe(tab, "saved") === DONE && bad[main] !== good && bad[main + ".bak"] === good, "no damaged import");
  await reload(tab);
  holds(tab, 5);
  check(probe(tab, "recovered") === 1, "the import was taken for a save");
  await save(tab, DONE);
  const after = await records();
  check(after[main] !== bad[main] && after[main + ".bak"] === good, "the damaged import replaced the good backup");
  await reload(tab);
  holds(tab, 6);
  await close(tab);
}
/** Nothing else is written, so nobody asks the store for a status. */
async function deletes() {
  const tab = await open();
  const view = () => tab.sausage.stats().storage;
  const before = await records();
  const files = tab.IDBObjectStore.prototype;
  const remove = files.delete;
  // The save goes, and then its backup does not: both have to stay.
  files.delete = function (key) {
    if (String(key).endsWith(".bak")) throw new tab.DOMException("no", "UnknownError");
    return remove.call(this, key);
  };
  press(tab, "x");
  check(view().pending === 1 && !view().slots.length, "no delete on its way");
  await until("refused delete", () => !view().pending);
  check(view().slots.length === 1 && codes(tab).includes("web.storage_failed default/main"), "untold: " + codes(tab));
  check(same(before, await records()), "half of a delete was kept");
  files.delete = remove;
  press(tab, "x");
  await until("delete", () => !view().pending);
  check(!view().slots.length && !codes(tab).length, "still there: " + codes(tab));
  await reload(tab);
  holds(tab, 0, 6);
  await close(tab);
}
/** What comes after the page has stopped touches nothing. */
async function teardown() {
  const stop = new AbortController();
  let touched = 0;
  const memory = {
    text: () => "extra",
    bytes(_: number, n: number) {
      touched++;
      return new Uint8Array(n);
    },
  };
  const io = optionalPacks(new URL(location.href), [{ id: "extra", url: "extra.patty" }], stop.signal, memory);
  const ticket = io.sausage_web_pack_fetch(0, 5, 0);
  stop.abort();
  await pause(50);
  io.sausage_web_pack_take(ticket, 0, 0, 0);
  const late = io.sausage_web_pack_fetch(0, 5, 0);
  check(!io.sausage_web_pack_poll(ticket, 0, 1, 0, 9) && !io.sausage_web_pack_poll(late, 0, 1, 0, 9) && !touched, "settled after the end");
}
async function packs() {
  await serve("good");
  let tab = await open();
  const plain = () => probe(tab, "extra") === UNAVAILABLE && probe(tab, "generation") === 1;
  check(plain(), "the optional pack is there from the start");
  const frames = probe(tab, "frames");
  press(tab, "f");
  check(probe(tab, "pack") === PENDING && plain(), "the fetch blocked");
  await until("optional pack", () => probe(tab, "pack") !== PENDING);
  const drawn = probe(tab, "frames") - frames;
  check(drawn > 5, "frames while it came: " + drawn);
  check(
    probe(tab, "pack") === DONE && probe(tab, "extra") === READABLE && probe(tab, "generation") === 2,
    "not mounted: " + JSON.stringify(tab.sausage.stats().pack_problems),
  );
  await close(tab);

  tab = await open();
  const refused: string[] = [];
  for (const kind of ["corrupt", "short", "missing"]) {
    await serve(kind);
    press(tab, "f");
    await until(kind + " pack", () => probe(tab, "pack") !== PENDING);
    const { pack_problems, lastLog } = tab.sausage.stats();
    check(probe(tab, "pack") === FAILED && plain() && !lastLog, kind + " pack was taken " + lastLog);
    // A pack that did not come leaves what was told of the one before.
    refused.push(kind + ": " + (kind === "missing" ? "no answer" : pack_problems.map((p: any) => p.pack_id + " " + p.what.code)));
    const now = probe(tab, "frames");
    await until("frames after a " + kind + " pack", () => probe(tab, "frames") > now + 5);
  }
  check(refused[0].endsWith("extra content.damaged_pack"), "refusal untold: " + refused);
  await serve("good");
  press(tab, "f");
  await until("good pack", () => probe(tab, "pack") !== PENDING);
  check(probe(tab, "pack") === DONE && probe(tab, "extra") === READABLE && probe(tab, "generation") === 2, "no second try");
  await until("cleared", () => !tab.sausage.stats().pack_problems.length);
  await close(tab);
  return { drawn, refused };
}
async function proof() {
  const ends: Record<string, unknown> = {};
  for (const part of [persistence, recovery, quota, tabs, imports, deletes, teardown, packs]) {
    ends[part.name] = (await part()) ?? "passed";
    done.push(part.name);
  }
  return { ok: true, ...ends };
}
const report = (data: object) => fetch("/" + token, { method: "POST", body: JSON.stringify(data) });
proof().then(report, (error) => report({ done, stage, error: String(error), stack: error.stack }));
