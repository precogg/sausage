/** The rendezvous server (ADR 0114, slice 7) over real sockets on this machine, with a clock that the test moves. */
import { afterEach, expect, test } from "bun:test";
import { createHmac } from "node:crypto";
import { mkdtempSync, readdirSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { ROOT } from "./lib/run";
import {
  CODE_ALPHABET, DEFAULT_LIMITS, HOST_PEER, type ClientMessage, type RendezvousOptions, type RendezvousServer, type ServerMessage,
  createRendezvousServer, limitKey, makeRoomCode, mintTurnCredentials, readOptions, readRoomCode,
} from "./rendezvous";

const PAGE = "http://localhost:3000";
const TURN = { secret: "north-remembers", urls: ["turn:relay.example:3478?transport=udp", "turns:relay.example:5349"], ttl_s: 300 };

let cleanup: (() => unknown)[] = [];
afterEach(async () => { for (const end of cleanup.reverse()) await end(); cleanup = []; });

type Of<T extends ServerMessage["type"]> = Extract<ServerMessage, { type: T }>;

/** A server and the clock that it goes by. */
function start(options: RendezvousOptions = {}): { server: RendezvousServer; clock: { ms: number } } {
  const clock = { ms: 1_800_000_000_000 };
  // The sweep is called by hand.
  const server = createRendezvousServer({ port: 0, now: () => clock.ms, sweep_ms: 3_600_000, ...options });
  cleanup.push(() => server.stop());
  return { server, clock };
}

class Player {
  private readonly heard: ServerMessage[] = [];
  private wake?: () => void;
  closed?: number;
  private constructor(readonly ws: WebSocket) {
    ws.onmessage = (e) => { this.heard.push(JSON.parse(e.data as string)); this.wake?.(); };
    ws.onclose = (e) => { this.closed = e.code; this.wake?.(); };
  }

  /** `closed` is set when the server did not let it in. */
  static async open(server: RendezvousServer, headers: Record<string, string> = { origin: PAGE }): Promise<Player> {
    const ws = new WebSocket(`ws://127.0.0.1:${server.port}/v1/ws`, { headers } as never);
    const player = new Player(ws);
    cleanup.push(() => ws.close());
    await new Promise<void>((done) => {
      ws.addEventListener("open", () => done());
      ws.addEventListener("close", () => done());
      ws.addEventListener("error", () => done());
    });
    if (ws.readyState !== WebSocket.OPEN) player.closed ??= 1006;
    return player;
  }

  raw(data: string | Uint8Array<ArrayBuffer>): void { this.ws.send(data); }
  say(message: ClientMessage): void { this.raw(JSON.stringify(message)); }

  private async until(what: string, ready: () => boolean): Promise<void> {
    const end = Date.now() + 3000;
    while (!ready()) {
      if (Date.now() > end) throw new Error(`no ${what} came; heard ${JSON.stringify(this.heard)}, closed ${this.closed}`);
      await new Promise<void>((done) => { this.wake = done; setTimeout(done, 50); });
    }
  }

  /** The next message, which must be of this type. */
  async next<T extends ServerMessage["type"]>(type: T): Promise<Of<T>> {
    await this.until(type, () => this.heard.length > 0);
    const message = this.heard.shift()!;
    if (message.type !== type) throw new Error(`wanted ${type}, heard ${JSON.stringify(message)}`);
    return message as Of<T>;
  }

  async refusedWith(code: string): Promise<Of<"error">> {
    const e = await this.next("error");
    expect(e.code as string).toBe(code);
    return e;
  }

  async gone(): Promise<number> { await this.until("close", () => this.closed !== undefined); return this.closed!; }

  /** Nothing else was on its way: the answer to a ping comes next. */
  async quiet(): Promise<void> { this.say({ type: "ping" }); await this.next("pong"); }
}

async function hosting(server: RendezvousServer, max_members?: number): Promise<{ host: Player; room: string; host_token: string }> {
  const host = await Player.open(server);
  host.say({ type: "create_room", max_members });
  const { room, host_token } = await host.next("room_created");
  return { host, room, host_token };
}

async function waiting(server: RendezvousServer, host: Player, room: string, name?: string): Promise<{ guest: Player; peer: number }> {
  const guest = await Player.open(server);
  guest.say({ type: "join", room, name });
  const { peer } = await guest.next("join_pending");
  expect(await host.next("join_request")).toEqual({ type: "join_request", room, peer, name: name ?? "" });
  return { guest, peer };
}

async function joined(server: RendezvousServer, h: { host: Player; room: string; host_token: string }) {
  const { guest, peer } = await waiting(server, h.host, h.room);
  h.host.say({ type: "accept", room: h.room, host_token: h.host_token, peer });
  const forHost = await h.host.next("peer_accepted");
  const forGuest = await guest.next("join_accepted");
  return { guest, peer, forHost, forGuest };
}

// ---------- meeting

test("a host opens a room, and lets a guest in", async () => {
  const { server } = start();
  const host = await Player.open(server);
  host.say({ type: "create_room", max_members: 4, id: 7 });
  const made = await host.next("room_created");
  expect(made).toMatchObject({ id: 7, peer: HOST_PEER, max_members: 4, relay_only: false });
  expect(made.room).toMatch(new RegExp(`^[${CODE_ALPHABET}]{6}$`));
  expect(made.host_token.length).toBeGreaterThanOrEqual(43);
  const { room, host_token } = made;

  // The name is shown to the host, so it has no characters that turn or hide text.
  const guest = await Player.open(server);
  guest.say({ type: "join", room, name: ` Ann\u202e\u0007${"n".repeat(99)}`, id: 1 });
  expect(await guest.next("join_pending")).toEqual({ type: "join_pending", id: 1, room, peer: 2 });
  expect(await host.next("join_request")).toEqual({ type: "join_request", room, peer: 2, name: `Ann${"n".repeat(29)}` });
  host.say({ type: "accept", room, host_token, peer: 2 });
  await host.next("peer_accepted");
  await guest.next("join_accepted");
  expect(server.view()).toMatchObject({ sockets: 2, rooms: [{ members: 2, pending: 0, max_members: 4 }] });
  expect(JSON.stringify(server.view())).not.toContain(room);
});

test("what a guest and a host signal before the guest was let in is refused, and never arrives", async () => {
  const { server } = start({ turn: TURN });
  const h = await hosting(server);
  const { guest, peer } = await waiting(server, h.host, h.room);
  const candidate = "candidate:1 1 udp 2122260223 192.168.1.7 50000 typ host";
  guest.say({ type: "signal", room: h.room, to: HOST_PEER, kind: "offer", sdp: "v=0" });
  await guest.refusedWith("not_accepted");
  guest.say({ type: "signal", room: h.room, to: HOST_PEER, kind: "ice", candidate, sdp_mid: "0", sdp_m_line_index: 0, id: 3 });
  expect(await guest.refusedWith("not_accepted")).toMatchObject({ id: 3, request: "signal" });
  guest.say({ type: "get_ice", room: h.room });
  await guest.refusedWith("not_accepted");
  h.host.say({ type: "signal", room: h.room, to: peer, kind: "ice", candidate, sdp_mid: null, sdp_m_line_index: null });
  await h.host.refusedWith("not_accepted");
  await h.host.quiet();
  await guest.quiet();

  h.host.say({ type: "accept", room: h.room, host_token: h.host_token, peer, id: 9 });
  expect(await h.host.next("peer_accepted")).toMatchObject({ id: 9, peer });
  expect(await guest.next("join_accepted")).toMatchObject({ room: h.room, peer, host: HOST_PEER });
  h.host.say({ type: "signal", room: h.room, to: peer, kind: "offer", sdp: "v=0 offer" });
  expect(await guest.next("signal")).toEqual({ type: "signal", room: h.room, from: HOST_PEER, kind: "offer", sdp: "v=0 offer" });
  guest.say({ type: "signal", room: h.room, to: HOST_PEER, kind: "answer", sdp: "v=0 answer" });
  expect(await h.host.next("signal")).toEqual({ type: "signal", room: h.room, from: peer, kind: "answer", sdp: "v=0 answer" });
  guest.say({ type: "signal", room: h.room, to: HOST_PEER, kind: "ice", candidate, sdp_mid: "0", sdp_m_line_index: 0 });
  expect(await h.host.next("signal")).toEqual({ type: "signal", room: h.room, from: peer, kind: "ice", candidate, sdp_mid: "0", sdp_m_line_index: 0 });
  // The end of the candidates, and fields left out.
  h.host.raw(JSON.stringify({ type: "signal", room: h.room, to: peer, kind: "ice", candidate: "" }));
  expect(await guest.next("signal")).toEqual({ type: "signal", room: h.room, from: HOST_PEER, kind: "ice", candidate: "", sdp_mid: null, sdp_m_line_index: null });
});

test("a code is taken as people type it", async () => {
  const { server } = start();
  const h = await hosting(server);
  const guest = await Player.open(server);
  guest.say({ type: "join", room: ` ${h.room.slice(0, 3).toLowerCase()}-${h.room.slice(3)} ` });
  expect((await guest.next("join_pending")).room).toBe(h.room);
});

test("a guest that goes is told to the host, and a host that goes ends the room", async () => {
  const { server } = start();
  const h = await hosting(server);
  const a = await joined(server, h);
  const b = await joined(server, h);
  const c = await waiting(server, h.host, h.room);
  a.guest.ws.close();
  expect(await h.host.next("peer_left")).toEqual({ type: "peer_left", room: h.room, peer: a.peer, reason: "disconnected" });
  c.guest.say({ type: "leave", room: h.room });
  await c.guest.next("left");
  expect(await h.host.next("join_cancelled")).toEqual({ type: "join_cancelled", room: h.room, peer: c.peer, reason: "left" });
  // A number does not come back.
  const d = await waiting(server, h.host, h.room);
  expect(d.peer).toBe(c.peer + 1);
  h.host.ws.close();
  expect(await b.guest.next("room_closed")).toEqual({ type: "room_closed", room: h.room, reason: "host_left" });
  expect((await d.guest.next("room_closed")).reason).toBe("host_left");
  expect(server.view().rooms).toEqual([]);
  b.guest.say({ type: "signal", room: h.room, to: HOST_PEER, kind: "offer", sdp: "x" });
  await b.guest.refusedWith("not_in_room");
  b.guest.say({ type: "join", room: h.room });
  await b.guest.refusedWith("room_not_found");
});

test("a host turns a guest away, puts one out, and closes the room", async () => {
  const { server } = start();
  const h = await hosting(server);
  const a = await waiting(server, h.host, h.room);
  h.host.say({ type: "reject", room: h.room, host_token: h.host_token, peer: a.peer });
  expect((await a.guest.next("join_rejected")).reason).toBe("rejected");
  await h.host.next("peer_rejected");
  h.host.say({ type: "accept", room: h.room, host_token: h.host_token, peer: a.peer });
  await h.host.refusedWith("peer_not_found");
  const b = await joined(server, h);
  h.host.say({ type: "kick", room: h.room, host_token: h.host_token, peer: b.peer });
  await b.guest.next("kicked");
  await h.host.next("peer_kicked");
  b.guest.say({ type: "signal", room: h.room, to: HOST_PEER, kind: "offer", sdp: "x" });
  await b.guest.refusedWith("not_in_room");
  h.host.say({ type: "close_room", room: h.room, host_token: h.host_token, id: 5 });
  expect(await h.host.next("room_closed")).toEqual({ type: "room_closed", id: 5, room: h.room, reason: "closed" });
});

// ---------- the relay

test("relay credentials are short-lived, as coturn checks them, and only for those let in", async () => {
  const { server, clock } = start({ turn: TURN, stun_urls: ["stun:relay.example:3478"] });
  const h = await hosting(server);
  const { guest, forHost, forGuest } = await joined(server, h);
  for (const ice of [forHost.ice, forGuest.ice]) {
    expect(ice).toMatchObject({ relay_only: false, ttl_s: 300, expires_at: clock.ms / 1000 + 300 });
    expect(ice.ice_servers[0]).toEqual({ urls: ["stun:relay.example:3478"] });
    const { urls, username, credential } = ice.ice_servers[1];
    expect(urls).toEqual(TURN.urls);
    expect(username).toMatch(new RegExp(`^${ice.expires_at}:[\\w-]+$`));
    expect(credential).toBe(createHmac("sha1", TURN.secret).update(username!).digest("base64"));
  }
  expect(forHost.ice.ice_servers[1].username).not.toBe(forGuest.ice.ice_servers[1].username);
  clock.ms += 200_000;
  guest.say({ type: "get_ice", room: h.room });
  expect((await guest.next("ice")).ice.expires_at).toBe(clock.ms / 1000 + 300);
  // The secret itself, and the room's code, are in none of it.
  expect(JSON.stringify([forHost, forGuest])).not.toContain(TURN.secret);
  expect(forGuest.ice.ice_servers[1].username).not.toContain(h.room);
});

test("the HMAC is the one of RFC 2202", () => {
  // Test case 2 has the key "Jefe". The name here is chosen by the function, so this checks the same function of the platform.
  expect(createHmac("sha1", "Jefe").update("what do ya want for nothing?").digest("hex")).toBe("effcdf6ae5eb2fa2d27416d5f184df9c259a7c79");
  expect(mintTurnCredentials({ ...TURN, secret: "Jefe" }, "ann", 1_000_999)).toEqual({ username: "1300:ann", expires_at: 1300, credential: createHmac("sha1", "Jefe").update("1300:ann").digest("base64") });
});

test("relay-only says so and names no STUN server, also when there is no relay", async () => {
  const withRelay = start({ turn: TURN, stun_urls: ["stun:s.example"], relay_only: true });
  const { forGuest } = await joined(withRelay.server, await hosting(withRelay.server));
  expect(forGuest.ice.relay_only).toBe(true);
  expect(forGuest.ice.ice_servers.map((s) => s.urls)).toEqual([TURN.urls]);
  const without = start({ stun_urls: ["stun:s.example"], relay_only: true });
  expect((await joined(without.server, await hosting(without.server))).forGuest.ice).toEqual({ relay_only: true, ice_servers: [], expires_at: 0, ttl_s: 0 });
});

// ---------- abuse

test("only the host's socket with the host's token has power over a room", async () => {
  const { server } = start();
  const h = await hosting(server);
  const { guest } = await joined(server, h);
  const other = await waiting(server, h.host, h.room);
  const stranger = await hosting(server);
  const wrong = "x".repeat(h.host_token.length);
  for (const type of ["accept", "reject", "kick", "close_room"] as const) {
    // A guess of the token, and also the true one from another socket.
    for (const [who, host_token] of [[guest, wrong], [guest, h.host_token], [other.guest, h.host_token], [stranger.host, stranger.host_token], [h.host, wrong], [h.host, ""], [h.host, 5]] as const) {
      who.raw(JSON.stringify({ type, room: h.room, host_token, peer: other.peer }));
      await who.refusedWith("unauthorized");
    }
  }
  expect(server.view().rooms[0]).toMatchObject({ members: 2, pending: 1 });
  await other.guest.quiet();
});

test("a guest cannot signal to another guest, or into a room that it is not in", async () => {
  const { server } = start();
  const h = await hosting(server);
  const [a, b] = [await joined(server, h), await joined(server, h)];
  a.guest.say({ type: "signal", room: h.room, to: b.peer, kind: "offer", sdp: "x" });
  await a.guest.refusedWith("unauthorized");
  const stranger = await Player.open(server);
  stranger.say({ type: "signal", room: h.room, to: HOST_PEER, kind: "offer", sdp: "x" });
  await stranger.refusedWith("not_in_room");
  h.host.say({ type: "signal", room: h.room, to: 99, kind: "offer", sdp: "x" });
  await h.host.refusedWith("peer_not_found");
  await b.guest.quiet();
});

test("malformed messages get an error, and the socket goes on", async () => {
  const { server } = start();
  const h = await hosting(server);
  const { peer } = await joined(server, h);
  const bad: [string | Uint8Array<ArrayBuffer>, string][] = [
    ["{", "malformed"], ["", "malformed"], ["null", "malformed"], ["[]", "malformed"], ["7", "malformed"], ["{}", "malformed"], ['{"type":7}', "malformed"],
    [new Uint8Array([1, 2, 3]), "malformed"], ['{"type":"ping","id":-1}', "malformed"], ['{"type":"ping","id":"1"}', "malformed"], ['{"type":"open_sesame"}', "unknown_type"],
    ['{"type":"constructor"}', "unknown_type"],
    [JSON.stringify({ type: "signal", room: h.room, to: peer, kind: "offer" }), "malformed"],
    [JSON.stringify({ type: "signal", room: h.room, to: peer, kind: "shout", sdp: "x" }), "malformed"],
    [JSON.stringify({ type: "signal", room: h.room, to: peer, kind: "ice", candidate: 5 }), "malformed"],
    [JSON.stringify({ type: "signal", room: h.room, to: "2", kind: "offer", sdp: "x" }), "malformed"],
    [JSON.stringify({ type: "accept", room: h.room, host_token: h.host_token, peer: 1.5 }), "malformed"],
    ['{"type":"create_room"}', "already_in_room"],
  ];
  for (const [text, code] of bad) { h.host.raw(text); await h.host.refusedWith(code); }
  await h.host.quiet();
  const fresh = await Player.open(server);
  for (const max_members of [1, 0, -2, 2.5, "4", 1e300]) { fresh.raw(JSON.stringify({ type: "create_room", max_members })); await fresh.refusedWith("malformed"); }
  fresh.raw('{"type":"join","room":["K7QF2M"]}');
  await fresh.refusedWith("malformed");
});

test("a message that is too big is refused and ends the socket, and its room", async () => {
  const { server } = start({ limits: { max_payload_bytes: 1024 } });
  const h = await hosting(server);
  const { guest, peer } = await joined(server, h);
  // Bytes count, not characters.
  h.host.say({ type: "signal", room: h.room, to: peer, kind: "offer", sdp: "é".repeat(700) });
  await h.host.refusedWith("payload_too_large");
  expect(await h.host.gone()).toBe(1009);
  expect((await guest.next("room_closed")).reason).toBe("host_left");
  // One that is far too big is not even read.
  guest.raw("x".repeat(100_000));
  expect(await guest.gone()).toBeGreaterThan(1000);
  expect(server.view()).toMatchObject({ sockets: 0, rooms: [] });
});

test("pages of other origins are kept out of the socket and of HTTP", async () => {
  const { server } = start({ origins: ["https://Game.example/"] });
  for (const origin of ["https://evil.example", "http://game.example", "https://game.example.evil.example", "https://game.example:444", "null", PAGE]) {
    expect((await Player.open(server, { origin })).closed).toBeDefined();
    const r = await fetch(`http://127.0.0.1:${server.port}/v1/health`, { headers: { origin } });
    expect([r.status, ((await r.json()) as { code: string }).code]).toEqual([403, "origin_forbidden"]);
    expect(r.headers.get("access-control-allow-origin")).toBeNull();
  }
  expect((await Player.open(server, {})).closed).toBeDefined();
  expect((await Player.open(server, { origin: "https://game.example" })).closed).toBeUndefined();
  const health = await fetch(`http://127.0.0.1:${server.port}/v1/health`, { headers: { origin: "https://game.example" } });
  expect(await health.json()).toEqual({ ok: true, v: 1 });
  expect(health.headers.get("access-control-allow-origin")).toBe("https://game.example");
});

test("with no origins named, only pages of this machine get in", async () => {
  const { server } = start();
  for (const origin of ["http://localhost:5173", "https://localhost", "http://127.0.0.1:8080", "http://[::1]:3000"]) expect((await Player.open(server, { origin })).closed).toBeUndefined();
  for (const origin of ["https://localhost.evil.example", "http://192.168.1.4", "http://localhost@evil.example"]) expect((await Player.open(server, { origin })).closed).toBeDefined();
  const native = start({ allow_missing_origin: true });
  expect((await Player.open(native.server, {})).closed).toBeUndefined();
});

test("other paths and plain requests get a clean error", async () => {
  const { server } = start();
  const get = async (path: string) => { const r = await fetch(`http://127.0.0.1:${server.port}${path}`, { headers: { origin: PAGE } }); return [r.status, ((await r.json()) as { code: string }).code]; };
  expect(await get("/")).toEqual([404, "not_found"]);
  expect(await get("/v1/ws")).toEqual([426, "upgrade_required"]);
});

test("a flood of messages is refused, and closes the socket when it goes on", async () => {
  const { server, clock } = start({ limits: { messages: { burst: 5, per_second: 2 }, max_strikes: 10 } });
  const a = await Player.open(server);
  for (let i = 0; i < 5; i++) await a.quiet();
  a.say({ type: "ping" });
  expect((await a.refusedWith("rate_limited")).retry_after_ms).toBe(500);
  // Another socket of the same address has no allowance of its own.
  const b = await Player.open(server);
  b.say({ type: "ping" });
  await b.refusedWith("rate_limited");
  clock.ms += 500;
  await a.quiet();
  for (let i = 0; i < 10; i++) { a.say({ type: "ping" }); await a.refusedWith("rate_limited"); }
  expect(await a.gone()).toBe(1008);
});

test("a flood of connections is refused", async () => {
  const { server, clock } = start({ limits: { connections: { burst: 3, per_second: 1 } } });
  for (let i = 0; i < 3; i++) expect((await Player.open(server)).closed).toBeUndefined();
  expect((await Player.open(server)).closed).toBeDefined();
  const r = await fetch(`http://127.0.0.1:${server.port}/v1/health`);
  expect([r.status, r.headers.get("retry-after")]).toEqual([429, "1"]);
  expect(await r.json()).toMatchObject({ type: "error", code: "rate_limited", retry_after_ms: 1000 });
  clock.ms += 1000;
  expect((await Player.open(server)).closed).toBeUndefined();
});

test("sockets are capped for an address and in all", async () => {
  const one = start({ client_ip_header: "x-real-ip", limits: { max_sockets_per_ip: 2, max_sockets: 3 } });
  const from = (ip: string) => Player.open(one.server, { origin: PAGE, "x-real-ip": ip });
  const first = await from("10.0.0.1");
  expect((await from("10.0.0.1")).closed).toBeUndefined();
  expect((await from("10.0.0.1")).closed).toBeDefined();
  expect((await from("10.0.0.2")).closed).toBeUndefined();
  expect((await from("10.0.0.3")).closed).toBeDefined();
  first.ws.close();
  await first.gone();
  while (one.server.view().sockets > 2) await Bun.sleep(5);
  expect((await from("10.0.0.3")).closed).toBeUndefined();
});

test("who guesses codes is locked out, also from a room that is there, and others are not", async () => {
  const { server, clock } = start({ client_ip_header: "x-real-ip", limits: { failed_joins: 4, failed_join_window_ms: 10_000, failed_join_lockout_ms: 60_000 } });
  const h = await hosting(server);
  const from = (ip: string) => Player.open(server, { origin: PAGE, "x-real-ip": ip });
  const wrong = h.room === "222222" ? "333333" : "222222";
  const guesser = await from("10.0.0.9");
  for (let i = 0; i < 3; i++) { guesser.say({ type: "join", room: wrong }); await guesser.refusedWith("room_not_found"); }
  // A code that can be none counts too.
  guesser.say({ type: "join", room: "nonsense!" });
  expect((await guesser.refusedWith("brute_force_blocked")).retry_after_ms).toBe(60_000);
  guesser.say({ type: "join", room: h.room });
  await guesser.refusedWith("brute_force_blocked");
  // A new socket does not help, but another address is not hurt.
  const again = await from("10.0.0.9");
  again.say({ type: "join", room: h.room });
  await again.refusedWith("brute_force_blocked");
  const friend = await from("10.0.0.8");
  friend.say({ type: "join", room: h.room });
  await friend.next("join_pending");
  // Not forgotten by a sweep, and over when it is over.
  clock.ms += 59_000;
  server.sweep();
  again.say({ type: "join", room: h.room });
  expect((await again.refusedWith("brute_force_blocked")).retry_after_ms).toBe(1000);
  clock.ms += 1000;
  again.say({ type: "join", room: h.room });
  await again.next("join_pending");
  // Mistakes that are far apart are no guessing.
  const slow = await from("10.0.0.7");
  for (let i = 0; i < 8; i++) { slow.say({ type: "join", room: wrong }); await slow.refusedWith("room_not_found"); clock.ms += 5000; }
});

test("rooms, members and those who wait are capped", async () => {
  const { server } = start({ limits: { max_rooms: 2, max_members: 3, max_pending: 2 } });
  const h = await hosting(server, 99);
  await hosting(server);
  const third = await Player.open(server);
  third.say({ type: "create_room" });
  await third.refusedWith("too_many_rooms");
  const [a, b] = [await waiting(server, h.host, h.room), await waiting(server, h.host, h.room)];
  third.say({ type: "join", room: h.room });
  await third.refusedWith("too_many_pending");
  h.host.say({ type: "accept", room: h.room, host_token: h.host_token, peer: a.peer });
  await h.host.next("peer_accepted");
  // Asked while there was a place, and the last one goes to another.
  const c = await waiting(server, h.host, h.room);
  h.host.say({ type: "accept", room: h.room, host_token: h.host_token, peer: b.peer });
  await h.host.next("peer_accepted");
  h.host.say({ type: "accept", room: h.room, host_token: h.host_token, peer: c.peer });
  await h.host.refusedWith("room_full");
  third.say({ type: "join", room: h.room });
  await third.refusedWith("room_full");
  const mine = start({ limits: { max_rooms_per_ip: 1, max_pending_per_ip: 1 } });
  const only = await hosting(mine.server);
  const other = await Player.open(mine.server);
  other.say({ type: "create_room" });
  await other.refusedWith("too_many_rooms");
  await waiting(mine.server, only.host, only.room);
  other.say({ type: "join", room: only.room });
  await other.refusedWith("too_many_pending");
});

test("rooms end when nobody uses them, and at their greatest age", async () => {
  const { server, clock } = start({ limits: { room_idle_ms: 10_000, room_max_age_ms: 35_000, idle_socket_ms: 5_000, pending_ttl_ms: 8_000 } });
  const [idle, used] = [await hosting(server), await hosting(server)];
  const { guest } = await joined(server, used);
  clock.ms += 9_000;
  await used.host.quiet();
  clock.ms += 1_000;
  server.sweep();
  expect((await idle.host.next("room_closed")).reason).toBe("idle");
  expect(server.view().rooms.length).toBe(1);
  // One who only waits does not keep a room alive, and does not wait for ever.
  const w = await waiting(server, used.host, used.room);
  clock.ms += 8_000;
  await guest.quiet();
  server.sweep();
  expect((await w.guest.next("join_rejected")).reason).toBe("timed_out");
  expect(await used.host.next("join_cancelled")).toEqual({ type: "join_cancelled", room: used.room, peer: w.peer, reason: "timed_out" });
  // In no room for long: the socket goes.
  expect(await idle.host.gone()).toBe(1000);
  for (let i = 0; i < 2; i++) { clock.ms += 9_000; await used.host.quiet(); server.sweep(); }
  expect((await used.host.next("room_closed")).reason).toBe("expired");
  expect((await guest.next("room_closed")).reason).toBe("expired");
  expect(server.view().rooms).toEqual([]);
});

test("the sweep runs by itself, and addresses are forgotten", async () => {
  const { server, clock } = start({ sweep_ms: 10, limits: { room_idle_ms: 1000, idle_socket_ms: 1000 } });
  const h = await hosting(server);
  expect(server.view().tracked_ips).toBe(1);
  clock.ms += 600_000;
  expect((await h.host.next("room_closed")).reason).toBe("idle");
  clock.ms += 600_000;
  await h.host.gone();
  clock.ms += 600_000;
  const end = Date.now() + 2000;
  while (server.view().tracked_ips && Date.now() < end) await Bun.sleep(5);
  expect(server.view()).toMatchObject({ sockets: 0, rooms: [], tracked_ips: 0 });
});

test("too many addresses at once are refused rather than remembered", async () => {
  const { server } = start({ client_ip_header: "x-real-ip", limits: { max_tracked_ips: 2 } });
  const status = async (ip: string) => (await fetch(`http://127.0.0.1:${server.port}/v1/health`, { headers: { "x-real-ip": ip } })).status;
  expect([await status("10.0.0.1"), await status("10.0.0.2"), await status("10.0.0.3"), await status("10.0.0.1")]).toEqual([200, 200, 429, 200]);
});

// ---------- parts

test("limits go by an IPv4 address or an IPv6 /64, however it is written", () => {
  expect(limitKey("203.0.113.9")).toBe("203.0.113.9");
  expect(limitKey("::ffff:203.0.113.9")).toBe("203.0.113.9");
  expect(limitKey("2001:db8:1:2:3:4:5:6")).toBe("2001:db8:1:2::/64");
  expect(limitKey("2001:0DB8:1:2::1")).toBe("2001:db8:1:2::/64");
  expect(limitKey("2001:db8:1:3::1")).toBe("2001:db8:1:3::/64");
  expect(limitKey("fe80::1%eth0")).toBe("fe80:0:0:0::/64");
  expect(limitKey("::1")).toBe("0:0:0:0::/64");
});

test("a forged address in front of the proxy's own does not count", async () => {
  const { server } = start({ client_ip_header: "x-forwarded-for", limits: { connections: { burst: 1, per_second: 0 } } });
  const status = async (told: string) => (await fetch(`http://127.0.0.1:${server.port}/v1/health`, { headers: { "x-forwarded-for": told } })).status;
  expect([await status("1.1.1.1, 10.0.0.1"), await status("2.2.2.2, 10.0.0.1"), await status("10.0.0.2")]).toEqual([200, 429, 200]);
  // Without the setting, the header says nothing.
  const plain = start({ limits: { connections: { burst: 1, per_second: 0 } } });
  const direct = async (told: string) => (await fetch(`http://127.0.0.1:${plain.server.port}/v1/health`, { headers: { "x-forwarded-for": told } })).status;
  expect([await direct("10.0.0.1"), await direct("10.0.0.2")]).toEqual([200, 429]);
});

test("room codes are of letters and digits that nobody mixes up", () => {
  const codes = Array.from({ length: 500 }, makeRoomCode);
  expect(new Set(codes).size).toBeGreaterThan(498);
  for (const c of codes) expect(readRoomCode(c.toLowerCase())).toBe(c);
  for (const c of ["", "K7QF2", "K7QF2MM", "K7QF2O", "K7QF21", 5, null, undefined, "K".repeat(10_000)]) expect(readRoomCode(c)).toBeUndefined();
});

test("an operator's mistakes are named at the start", () => {
  for (const [options, told] of [
    [{ origins: ["*"] }, "no origin"], [{ origins: ["https://game.example/play"] }, "no path"], [{ port: 70_000 }, "65535"],
    [{ turn: { ...TURN, secret: "" } }, "TURN_SECRET"], [{ turn: { ...TURN, urls: [] } }, "TURN_URLS"], [{ turn: { ...TURN, urls: ["https://relay"] } }, "no relay"],
    [{ turn: { ...TURN, ttl_s: 1e9 } }, "86400"], [{ stun_urls: ["relay.example"] }, "no STUN"], [{ limits: { max_rooms: 0 } }, "max_rooms"],
  ] as [RendezvousOptions, string][]) expect(() => createRendezvousServer({ port: 0, ...options })).toThrow(told);
});

test("flags win over the environment, and each setting is read", () => {
  const env = { RENDEZVOUS_PORT: "9000", ALLOWED_ORIGINS: "https://a.example, https://b.example", TURN_SECRET: "s", TURN_URLS: "turn:r.example", RELAY_ONLY: "1", ROOM_IDLE_S: "60", MAX_MEMBERS: "8" };
  expect(readOptions(["--port", "9001"], env)).toEqual({
    hostname: "127.0.0.1", port: 9001, origins: ["https://a.example", "https://b.example"], client_ip_header: undefined, relay_only: true, stun_urls: [],
    turn: { secret: "s", urls: ["turn:r.example"], ttl_s: 300 }, limits: { room_idle_ms: 60_000, max_members: 8 },
  });
  expect(() => readOptions(["--port", "http"], {})).toThrow("whole number");
  expect(DEFAULT_LIMITS.max_members).toBe(16);
});

test("it runs as a program, writes no file, and stops when told to", async () => {
  const cwd = mkdtempSync(join(tmpdir(), "rendezvous-"));
  cleanup.push(() => rmSync(cwd, { recursive: true, force: true }));
  const child = Bun.spawn([process.execPath, join(ROOT, "tools/rendezvous.ts"), "--port", "0", "--origins", "https://game.example"], { cwd, stdout: "pipe", stderr: "inherit", env: { PATH: process.env.PATH, HOME: process.env.HOME } });
  cleanup.push(async () => { child.kill(); await child.exited; });
  const { value } = await child.stdout.getReader().read();
  const line = new TextDecoder().decode(value);
  const port = Number(/^rendezvous on 127\.0\.0\.1:(\d+), for https:\/\/game\.example/.exec(line)![1]);
  expect((await fetch(`http://127.0.0.1:${port}/v1/health`)).status).toBe(200);
  const host = await Player.open({ port } as RendezvousServer, { origin: "https://game.example" });
  host.say({ type: "create_room" });
  await host.next("room_created");
  expect(readdirSync(cwd)).toEqual([]);
  if (process.platform !== "win32") {
    child.kill("SIGTERM");
    expect(await child.exited).toBe(0);
    expect((await host.next("room_closed")).reason).toBe("shutdown");
  }
});
