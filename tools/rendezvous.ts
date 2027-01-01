#!/usr/bin/env bun
/**
 * The meeting point of browser games (ADR 0114, section 6): rooms by code, the host's word on who may join, and the WebRTC
 * offers, answers and ICE candidates of those let in. The game's own packets never come here. Each game runs its own.
 *
 *     bun tools/rendezvous.ts [--host 127.0.0.1] [--port 8787] [--origins https://game.example,https://www.game.example]
 *                             [--client-ip-header cf-connecting-ip] [--relay-only]
 *
 * Browsers on an https page need wss, so put it behind a proxy that ends TLS, and name the header in which that proxy puts
 * the client's address: without it, all players share the limits of one address. Name it only when nobody can get past the
 * proxy, as anybody can send a header.
 *
 *     RENDEZVOUS_HOST, RENDEZVOUS_PORT, ALLOWED_ORIGINS, CLIENT_IP_HEADER, RELAY_ONLY=1    as the flags, which win
 *     TURN_SECRET         the relay's shared secret: `static-auth-secret` of coturn. Only here, as others can see flags
 *     TURN_URLS           turn:relay.example:3478?transport=udp,turns:relay.example:5349
 *     TURN_TTL_S          how long a player's relay credentials last; 300
 *     STUN_URLS           stun:relay.example:3478
 *     ROOM_IDLE_S, ROOM_MAX_AGE_S, MAX_ROOMS, MAX_MEMBERS
 *
 * All of it is in memory: nothing is written to a disk, and a restart forgets every room.
 *
 * The protocol, version 1. `GET /v1/ws` opens a WebSocket; each frame is one JSON object of text. The types `ClientMessage` and
 * `ServerMessage` below are all of it. A client may put an `id` (a whole number) in a message, and the answer carries it.
 * One socket is in one room at most. Peer 1 is the host, and guests get 2, 3, ... in the order they ask; no number comes twice in
 * a room. `GET /v1/health` says `{"ok":true,"v":1}`. A browser cannot read why an upgrade was refused: it sees the socket close
 * before it opens.
 */
import { createHmac, randomBytes, randomInt, timingSafeEqual } from "node:crypto";
import { isIP } from "node:net";
import { parseArgs } from "node:util";

export const PROTOCOL_VERSION = 1;
export const HOST_PEER = 1;
/** Without 0 and O, 1, I and L, and U. */
export const CODE_ALPHABET = "23456789ABCDEFGHJKMNPQRSTVWXYZ";
export const CODE_LENGTH = 6;

// ---------- the protocol

export type SignalKind = "offer" | "answer" | "ice";
/** `sdp` with an offer or an answer. `candidate` with `ice`: "" says that there are no more. */
export type SignalBody =
  | { kind: "offer" | "answer"; sdp: string }
  | { kind: "ice"; candidate: string; sdp_mid: string | null; sdp_m_line_index: number | null };

/** `host_token` is the one from `room_created`. */
export type ClientMessage = { id?: number } & (
  | { type: "create_room"; max_members?: number }
  | { type: "join"; room: string; name?: string }
  | { type: "accept"; room: string; host_token: string; peer: number }
  | { type: "reject"; room: string; host_token: string; peer: number }
  | { type: "kick"; room: string; host_token: string; peer: number }
  | { type: "close_room"; room: string; host_token: string }
  | { type: "leave"; room: string }
  | ({ type: "signal"; room: string; to: number } & SignalBody)
  | { type: "get_ice"; room: string }
  | { type: "ping" }
);

export type IceServer = { urls: string[]; username?: string; credential?: string };
/** For `new RTCPeerConnection`. With `relay_only`, use `iceTransportPolicy: "relay"`, and say `net.no_route` when `ice_servers` is empty. */
export type Ice = {
  relay_only: boolean;
  ice_servers: IceServer[];
  /** Unix time in seconds when the relay's credentials end, and how long they last from now; 0 and 0 when there are none. */
  expires_at: number;
  ttl_s: number;
};

export type LeaveReason = "left" | "disconnected" | "kicked";
export type RejectReason = "rejected" | "timed_out";
export type CloseReason = "closed" | "host_left" | "idle" | "expired" | "shutdown";

export type ErrorCode =
  | "malformed" | "unknown_type" | "payload_too_large" | "rate_limited" | "brute_force_blocked" | "origin_forbidden" | "too_many_connections"
  | "too_many_rooms" | "room_not_found" | "room_full" | "too_many_pending" | "already_in_room" | "not_in_room" | "peer_not_found"
  | "not_accepted" | "unauthorized" | "not_found" | "upgrade_required";

export type ErrorMessage = {
  type: "error";
  code: ErrorCode;
  message: string;
  /** The type of the message that it answers, when that was known. */
  request?: string;
  id?: number;
  /** With `rate_limited` and `brute_force_blocked`. */
  retry_after_ms?: number;
};

export type ServerMessage =
  // Answers, with the `id` of what they answer.
  | { type: "room_created"; id?: number; room: string; host_token: string; peer: number; max_members: number; expires_in_ms: number; relay_only: boolean }
  | { type: "join_pending"; id?: number; room: string; peer: number }
  /** To the host, for `accept`. Its credentials are its own, not the guest's. */
  | { type: "peer_accepted"; id?: number; room: string; peer: number; ice: Ice }
  | { type: "peer_rejected"; id?: number; room: string; peer: number }
  | { type: "peer_kicked"; id?: number; room: string; peer: number }
  | { type: "left"; id?: number; room: string }
  | { type: "ice"; id?: number; room: string; ice: Ice }
  | { type: "pong"; id?: number }
  | ErrorMessage
  // Not asked for.
  | { type: "join_request"; room: string; peer: number; name: string }
  /** A guest that was not let in yet went away, or waited too long. */
  | { type: "join_cancelled"; room: string; peer: number; reason: "left" | "disconnected" | "timed_out" }
  /** To the guest. It waits for the host's offer, or makes one: the server does not mind which. */
  | { type: "join_accepted"; room: string; peer: number; host: number; ice: Ice }
  | { type: "join_rejected"; room: string; reason: RejectReason }
  | ({ type: "signal"; room: string; from: number } & SignalBody)
  /** To the host. */
  | { type: "peer_left"; room: string; peer: number; reason: "left" | "disconnected" }
  /** To the guest. */
  | { type: "kicked"; room: string }
  /** To everybody in it. To the host with `id`, when it closed the room itself. */
  | { type: "room_closed"; id?: number; room: string; reason: CloseReason };

// ---------- settings

/** So many at once, and then so many a second. */
export type Rate = { burst: number; per_second: number };

export type RendezvousLimits = {
  /** Upgrades and other HTTP requests of one address. */
  connections: Rate;
  /** Messages of one address, over all its sockets. */
  messages: Rate;
  /** A socket is closed after so many messages in a row that came too fast. */
  max_strikes: number;
  max_sockets: number;
  max_sockets_per_ip: number;
  max_rooms: number;
  max_rooms_per_ip: number;
  /** With the host. */
  max_members: number;
  max_pending: number;
  /** One address cannot take all the places for those who wait. */
  max_pending_per_ip: number;
  max_payload_bytes: number;
  /** Joins to rooms that are not there: so many within the window, and the address may not join at all for the lockout. */
  failed_joins: number;
  failed_join_window_ms: number;
  failed_join_lockout_ms: number;
  pending_ttl_ms: number;
  /** For a socket that is in no room. */
  idle_socket_ms: number;
  /** For a room in which nobody who was let in said anything, a `ping` included. */
  room_idle_ms: number;
  room_max_age_ms: number;
  /** Addresses remembered at once. */
  max_tracked_ips: number;
};

export type TurnConfig = { secret: string; urls: string[]; ttl_s: number };

export type RendezvousConfig = {
  hostname: string;
  port: number;
  /** Such as `https://game.example`. Empty: pages of this machine only, at any port. */
  origins: string[];
  /** Lets in clients that send no `Origin`, which browsers always do. */
  allow_missing_origin: boolean;
  /** The header in which a proxy puts the client's address. */
  client_ip_header?: string;
  turn?: TurnConfig;
  stun_urls: string[];
  relay_only: boolean;
  limits: RendezvousLimits;
  sweep_ms: number;
  /** Milliseconds, for tests. */
  now: () => number;
};

export type RendezvousOptions = Partial<Omit<RendezvousConfig, "limits">> & { limits?: Partial<RendezvousLimits> };

export const DEFAULT_LIMITS: RendezvousLimits = {
  connections: { burst: 30, per_second: 1 },
  messages: { burst: 300, per_second: 60 },
  max_strikes: 50,
  max_sockets: 10_000,
  max_sockets_per_ip: 32,
  max_rooms: 2_000,
  max_rooms_per_ip: 8,
  max_members: 16,
  max_pending: 16,
  max_pending_per_ip: 8,
  max_payload_bytes: 16 * 1024,
  failed_joins: 10,
  failed_join_window_ms: 60_000,
  failed_join_lockout_ms: 5 * 60_000,
  pending_ttl_ms: 60_000,
  idle_socket_ms: 60_000,
  room_idle_ms: 10 * 60_000,
  room_max_age_ms: 12 * 60 * 60_000,
  max_tracked_ips: 100_000,
};

export type RendezvousView = { sockets: number; rooms: { members: number; pending: number; max_members: number; age_ms: number; idle_ms: number }[]; tracked_ips: number; refused: Partial<Record<ErrorCode, number>> };

export type RendezvousServer = {
  port: number;
  hostname: string;
  /** What it holds, without codes, tokens, names or addresses. */
  view(): RendezvousView;
  /** Ends what is over its time. It runs by itself each `sweep_ms`. */
  sweep(): void;
  stop(): Promise<void>;
};

// ---------- small parts

/** Relay credentials as coturn's REST API has them: the name starts with the Unix time at which they end, and the password is its HMAC-SHA1. */
export function mintTurnCredentials(turn: TurnConfig, who: string, now_ms: number): { username: string; credential: string; expires_at: number } {
  const expires_at = Math.floor(now_ms / 1000) + turn.ttl_s;
  const username = `${expires_at}:${who}`;
  return { username, credential: createHmac("sha1", turn.secret).update(username).digest("base64"), expires_at };
}

export function makeRoomCode(): string {
  return Array.from({ length: CODE_LENGTH }, () => CODE_ALPHABET[randomInt(CODE_ALPHABET.length)]).join("");
}

/** As people type it: ` k7q-f2m `. Undefined when it can be no code. */
export function readRoomCode(text: unknown): string | undefined {
  if (typeof text !== "string" || text.length > 32) return undefined;
  const code = text.toUpperCase().replace(/[\s-]/g, "");
  return code.length === CODE_LENGTH && [...code].every((c) => CODE_ALPHABET.includes(c)) ? code : undefined;
}

/** What limits count by: an IPv4 address, or the /64 that one subscriber of IPv6 has. */
export function limitKey(address: string): string {
  const ip = address.split("%")[0].toLowerCase();
  if (isIP(ip) !== 6) return ip;
  // `URL` writes any form of it the same way, a mapped IPv4 address too.
  const [head, tail] = new URL(`http://[${ip}]`).hostname.slice(1, -1).split("::");
  const front = head ? head.split(":") : [];
  const back = tail ? tail.split(":") : [];
  const groups = tail === undefined ? front : [...front, ...Array(8 - front.length - back.length).fill("0"), ...back];
  if (groups.slice(0, 5).every((g) => g === "0") && groups[5] === "ffff") {
    const [a, b] = [parseInt(groups[6], 16), parseInt(groups[7], 16)];
    return `${a >> 8}.${a & 255}.${b >> 8}.${b & 255}`;
  }
  return `${groups.slice(0, 4).join(":")}::/64`;
}

/** A name to show: no control or direction characters, 32 characters at most. */
function cleanName(name: unknown): string {
  if (typeof name !== "string") return "";
  return [...name.normalize("NFC").replace(/[\p{C}\p{Zl}\p{Zp}]/gu, "").trim()].slice(0, 32).join("");
}

class Bucket {
  private tokens: number;
  constructor(private readonly rate: Rate, private at: number) { this.tokens = rate.burst; }
  private refill(now: number): void {
    this.tokens = Math.min(this.rate.burst, this.tokens + (Math.max(0, now - this.at) / 1000) * this.rate.per_second);
    this.at = now;
  }
  /** 0 when there was one to take, else the milliseconds until there is. */
  take(now: number): number {
    this.refill(now);
    if (this.tokens >= 1) { this.tokens -= 1; return 0; }
    return this.rate.per_second > 0 ? Math.max(1, Math.ceil(((1 - this.tokens) / this.rate.per_second) * 1000)) : 3_600_000;
  }
  full(now: number): boolean { this.refill(now); return this.tokens >= this.rate.burst; }
}

type Visitor = { connections: Bucket; messages: Bucket; sockets: number; rooms: number; failed: number[]; locked_until: number };
type Client = { ip: string; since: number; strikes: number; relay_name: string; room?: Room; peer: number; accepted: boolean; joined_at: number };
type Socket = Bun.ServerWebSocket<Client>;
type Room = { code: string; token: Buffer; host: Socket; members: Map<number, Socket>; pending: Map<number, Socket>; max_members: number; next_peer: number; created: number; active: number };

class Refusal extends Error {
  constructor(readonly code: ErrorCode, message: string, readonly retry_after_ms?: number) { super(message); }
}

const isCount = (n: unknown): n is number => typeof n === "number" && Number.isSafeInteger(n) && n >= 0;
const LOCAL_ORIGIN = /^https?:\/\/(localhost|127\.0\.0\.1|\[::1\])(:\d+)?$/;

/** Checks what an operator wrote, as a mistake here would open the server or shut everybody out. */
function readConfig(options: RendezvousOptions): RendezvousConfig {
  const config: RendezvousConfig = {
    hostname: "127.0.0.1", port: 8787, origins: [], allow_missing_origin: false, stun_urls: [], relay_only: false, sweep_ms: 1000, now: Date.now,
    ...options,
    limits: { ...DEFAULT_LIMITS, ...options.limits },
  };
  config.origins = config.origins.map((text) => {
    let origin = "null";
    try { origin = new URL(text).origin; } catch { /* refused below */ }
    if (origin === "null" || !/^https?:/.test(origin) || new URL(text).pathname !== "/") throw new Error(`"${text}" is no origin: write it as https://game.example, with no path. "*" is not taken, as any page could then use the server`);
    return origin;
  });
  if (!isCount(config.port) || config.port > 65535) throw new Error(`port ${config.port} is not from 0 to 65535`);
  for (const [key, value] of Object.entries(config.limits)) {
    const ok = typeof value === "number" ? isCount(value) && value > 0 : value.burst >= 1 && value.per_second >= 0;
    if (!ok) throw new Error(`the limit ${key} must be a whole number above 0`);
  }
  if (config.limits.max_members < 2) throw new Error("the limit max_members must be 2 or more, as the host counts");
  if (config.turn) {
    const { secret, urls, ttl_s } = config.turn;
    if (!secret) throw new Error("TURN_URLS needs TURN_SECRET, the relay's shared secret");
    if (!urls.length) throw new Error("TURN_SECRET needs TURN_URLS, such as turn:relay.example:3478");
    const bad = urls.find((u) => !/^turns?:/.test(u));
    if (bad !== undefined) throw new Error(`"${bad}" is no relay: write it as turn:relay.example:3478 or turns:relay.example:5349`);
    if (!isCount(ttl_s) || ttl_s < 30 || ttl_s > 86_400) throw new Error(`relay credentials that last ${ttl_s} s: from 30 to 86400 is right`);
  }
  const bad = config.stun_urls.find((u) => !/^stuns?:/.test(u));
  if (bad !== undefined) throw new Error(`"${bad}" is no STUN server: write it as stun:relay.example:3478`);
  return config;
}

// ---------- the server

export function createRendezvousServer(options: RendezvousOptions = {}): RendezvousServer {
  const config = readConfig(options);
  const { limits, now } = config;
  const rooms = new Map<string, Room>();
  const visitors = new Map<string, Visitor>();
  const sockets = new Set<Socket>();
  const refused: Partial<Record<ErrorCode, number>> = {};
  let forgot_at = -Infinity;
  /** Upgrades that are not open yet. */
  let opening = 0;

  const count = (code: ErrorCode) => { refused[code] = (refused[code] ?? 0) + 1; };
  // One that does not read is closed by `closeOnBackpressureLimit`.
  const send = (ws: Socket, message: ServerMessage) => { ws.send(JSON.stringify(message)); };

  // ----- addresses

  function forget(at: number): void {
    forgot_at = at;
    for (const [ip, v] of visitors) {
      v.failed = v.failed.filter((t) => at - t < limits.failed_join_window_ms);
      if (v.sockets === 0 && v.rooms === 0 && !v.failed.length && v.locked_until <= at && v.connections.full(at) && v.messages.full(at)) visitors.delete(ip);
    }
  }

  /** Undefined when too many are remembered already. */
  function visitor(ip: string): Visitor | undefined {
    const known = visitors.get(ip);
    if (known) return known;
    const at = now();
    if (visitors.size >= limits.max_tracked_ips && at - forgot_at >= 1000) forget(at);
    if (visitors.size >= limits.max_tracked_ips) return undefined;
    const v: Visitor = { connections: new Bucket(limits.connections, at), messages: new Bucket(limits.messages, at), sockets: 0, rooms: 0, failed: [], locked_until: 0 };
    visitors.set(ip, v);
    return v;
  }

  function addressOf(request: Request, server: Bun.Server<Client>): string {
    if (config.client_ip_header) {
      // The proxy adds to the end of what the client sent.
      const told = request.headers.get(config.client_ip_header)?.split(",").at(-1)?.trim() ?? "";
      if (isIP(told)) return limitKey(told);
    }
    return limitKey(server.requestIP(request)?.address ?? "unknown");
  }

  // ----- rooms

  function iceFor(client: Client): Ice {
    const ice_servers: IceServer[] = [];
    if (config.stun_urls.length && !config.relay_only) ice_servers.push({ urls: config.stun_urls });
    if (!config.turn) return { relay_only: config.relay_only, ice_servers, expires_at: 0, ttl_s: 0 };
    const { username, credential, expires_at } = mintTurnCredentials(config.turn, client.relay_name, now());
    ice_servers.push({ urls: config.turn.urls, username, credential });
    return { relay_only: config.relay_only, ice_servers, expires_at, ttl_s: config.turn.ttl_s };
  }

  function outOfRoom(ws: Socket): void {
    ws.data.room = undefined;
    ws.data.peer = 0;
    ws.data.accepted = false;
    ws.data.since = now();
  }

  function closeRoom(room: Room, reason: CloseReason, id?: number): void {
    if (rooms.get(room.code) !== room) return;
    rooms.delete(room.code);
    const owner = visitors.get(room.host.data.ip);
    if (owner) owner.rooms -= 1;
    for (const ws of [...room.members.values(), ...room.pending.values()]) {
      outOfRoom(ws);
      send(ws, { type: "room_closed", ...(ws === room.host && id !== undefined ? { id } : {}), room: room.code, reason });
    }
  }

  function leaveRoom(ws: Socket, reason: "left" | "disconnected"): void {
    const { room, peer } = ws.data;
    if (!room) return;
    if (ws === room.host) { closeRoom(room, "host_left"); return; }
    const waited = room.pending.delete(peer);
    room.members.delete(peer);
    outOfRoom(ws);
    send(room.host, waited ? { type: "join_cancelled", room: room.code, peer, reason } : { type: "peer_left", room: room.code, peer, reason });
  }

  /** The room that this socket is in, if the message is about that one. */
  function ownRoom(ws: Socket, message: Record<string, unknown>): Room {
    const room = ws.data.room;
    if (!room || readRoomCode(message.room) !== room.code) throw new Refusal("not_in_room", "this socket is not in that room");
    return room;
  }

  /** Only the host's socket with the host's token. Whether there is such a room is not told to others. */
  function hostedRoom(ws: Socket, message: Record<string, unknown>): Room {
    const room = ws.data.room;
    const token = Buffer.from(typeof message.host_token === "string" ? message.host_token : "");
    const right = room !== undefined && token.length === room.token.length && timingSafeEqual(token, room.token);
    if (!room || !right || ws !== room.host || readRoomCode(message.room) !== room.code) throw new Refusal("unauthorized", "only the host of a room may do that, with its host_token");
    return room;
  }

  function peerIn(message: Record<string, unknown>, among: Map<number, Socket>, what: string): [number, Socket] {
    if (!isCount(message.peer)) throw new Refusal("malformed", "peer must be a whole number");
    const ws = among.get(message.peer);
    if (!ws) throw new Refusal("peer_not_found", `peer ${message.peer} is not ${what}`);
    return [message.peer, ws];
  }

  function signalBody(m: Record<string, unknown>): SignalBody {
    if (m.kind === "offer" || m.kind === "answer") {
      if (typeof m.sdp !== "string" || !m.sdp) throw new Refusal("malformed", `an ${m.kind} needs sdp, a text`);
      return { kind: m.kind, sdp: m.sdp };
    }
    if (m.kind === "ice") {
      const [mid, line] = [m.sdp_mid ?? null, m.sdp_m_line_index ?? null];
      if (typeof m.candidate !== "string" || !(mid === null || typeof mid === "string") || !(line === null || isCount(line))) {
        throw new Refusal("malformed", "ice needs candidate, a text, and may have sdp_mid, a text, and sdp_m_line_index, a whole number");
      }
      return { kind: "ice", candidate: m.candidate, sdp_mid: mid, sdp_m_line_index: line };
    }
    throw new Refusal("malformed", 'kind must be "offer", "answer" or "ice"');
  }

  function create(ws: Socket, message: Record<string, unknown>, id: { id?: number }): void {
    if (ws.data.room) throw new Refusal("already_in_room", "this socket is in a room: leave that first");
    const wanted = message.max_members ?? limits.max_members;
    if (!isCount(wanted) || wanted < 2) throw new Refusal("malformed", "max_members must be a whole number, 2 or more: the host counts");
    const v = visitors.get(ws.data.ip)!;
    if (rooms.size >= limits.max_rooms || v.rooms >= limits.max_rooms_per_ip) throw new Refusal("too_many_rooms", "there are too many rooms now");
    let code = makeRoomCode();
    while (rooms.has(code)) code = makeRoomCode();
    const at = now();
    const token = randomBytes(32).toString("base64url");
    const room: Room = { code, token: Buffer.from(token), host: ws, members: new Map([[HOST_PEER, ws]]), pending: new Map(), max_members: Math.min(wanted, limits.max_members), next_peer: HOST_PEER + 1, created: at, active: at };
    rooms.set(code, room);
    v.rooms += 1;
    Object.assign(ws.data, { room, peer: HOST_PEER, accepted: true });
    send(ws, { type: "room_created", ...id, room: code, host_token: token, peer: HOST_PEER, max_members: room.max_members, expires_in_ms: limits.room_max_age_ms, relay_only: config.relay_only });
  }

  function join(ws: Socket, message: Record<string, unknown>, id: { id?: number }): void {
    const v = visitors.get(ws.data.ip)!;
    const at = now();
    // Before anything is said about the room, and also when the code is right: else a guesser would learn it.
    if (v.locked_until > at) throw new Refusal("brute_force_blocked", "too many joins to rooms that are not there", v.locked_until - at);
    if (ws.data.room) throw new Refusal("already_in_room", "this socket is in a room: leave that first");
    if (typeof message.room !== "string") throw new Refusal("malformed", "join needs room, a text");
    const room = rooms.get(readRoomCode(message.room) ?? "");
    if (!room) {
      v.failed = [...v.failed.filter((t) => at - t < limits.failed_join_window_ms), at];
      if (v.failed.length >= limits.failed_joins) {
        v.failed = [];
        v.locked_until = at + limits.failed_join_lockout_ms;
        throw new Refusal("brute_force_blocked", "too many joins to rooms that are not there", limits.failed_join_lockout_ms);
      }
      throw new Refusal("room_not_found", "there is no such room");
    }
    if (room.members.size >= room.max_members) throw new Refusal("room_full", "the room is full");
    const near = [...room.pending.values()].filter((p) => p.data.ip === ws.data.ip).length;
    if (room.pending.size >= limits.max_pending || near >= limits.max_pending_per_ip) throw new Refusal("too_many_pending", "too many wait for the host's answer");
    const peer = room.next_peer++;
    room.pending.set(peer, ws);
    Object.assign(ws.data, { room, peer, accepted: false, joined_at: at });
    send(ws, { type: "join_pending", ...id, room: room.code, peer });
    send(room.host, { type: "join_request", room: room.code, peer, name: cleanName(message.name) });
  }

  function accept(ws: Socket, message: Record<string, unknown>, id: { id?: number }): void {
    const room = hostedRoom(ws, message);
    const [peer, guest] = peerIn(message, room.pending, "waiting to join");
    if (room.members.size >= room.max_members) throw new Refusal("room_full", "the room is full");
    room.pending.delete(peer);
    room.members.set(peer, guest);
    guest.data.accepted = true;
    // The host first, so that it knows the peer before anything of theirs can come.
    send(ws, { type: "peer_accepted", ...id, room: room.code, peer, ice: iceFor(ws.data) });
    send(guest, { type: "join_accepted", room: room.code, peer, host: HOST_PEER, ice: iceFor(guest.data) });
  }

  function signal(ws: Socket, message: Record<string, unknown>): void {
    const room = ownRoom(ws, message);
    if (!ws.data.accepted) throw new Refusal("not_accepted", "the host has not let this peer in yet");
    if (!isCount(message.to)) throw new Refusal("malformed", "to must be a whole number");
    // Guests talk to the host only, and learn no address of another guest.
    if (ws !== room.host && message.to !== HOST_PEER) throw new Refusal("unauthorized", "a guest may signal to the host only");
    if (room.pending.has(message.to)) throw new Refusal("not_accepted", `peer ${message.to} was not let in yet`);
    const other = room.members.get(message.to);
    if (!other || other === ws) throw new Refusal("peer_not_found", `peer ${message.to} is not in the room`);
    send(other, { type: "signal", room: room.code, from: ws.data.peer, ...signalBody(message) });
  }

  function handle(ws: Socket, message: Record<string, unknown>, id: { id?: number }): void {
    switch (message.type) {
      case "create_room": return create(ws, message, id);
      case "join": return join(ws, message, id);
      case "accept": return accept(ws, message, id);
      case "reject": {
        const room = hostedRoom(ws, message);
        const [peer, guest] = peerIn(message, room.pending, "waiting to join");
        room.pending.delete(peer);
        outOfRoom(guest);
        send(guest, { type: "join_rejected", room: room.code, reason: "rejected" });
        return send(ws, { type: "peer_rejected", ...id, room: room.code, peer });
      }
      case "kick": {
        const room = hostedRoom(ws, message);
        const [peer, guest] = peerIn(message, room.members, "in the room");
        if (guest === ws) throw new Refusal("malformed", "the host cannot kick itself: close the room");
        room.members.delete(peer);
        outOfRoom(guest);
        send(guest, { type: "kicked", room: room.code });
        return send(ws, { type: "peer_kicked", ...id, room: room.code, peer });
      }
      case "close_room": return closeRoom(hostedRoom(ws, message), "closed", id.id);
      case "leave": {
        const room = ownRoom(ws, message);
        leaveRoom(ws, "left");
        // The host heard `room_closed`.
        return ws === room.host ? undefined : send(ws, { type: "left", ...id, room: room.code });
      }
      case "signal": return signal(ws, message);
      case "get_ice": {
        const room = ownRoom(ws, message);
        if (!ws.data.accepted) throw new Refusal("not_accepted", "the host has not let this peer in yet");
        return send(ws, { type: "ice", ...id, room: room.code, ice: iceFor(ws.data) });
      }
      case "ping": return send(ws, { type: "pong", ...id });
      default: throw new Refusal(typeof message.type === "string" ? "unknown_type" : "malformed", "type is none that this server knows");
    }
  }

  function hear(ws: Socket, data: string | Buffer): void {
    const id: { id?: number } = {};
    let request: string | undefined;
    try {
      const wait = visitors.get(ws.data.ip)!.messages.take(now());
      if (wait) {
        ws.data.strikes += 1;
        throw new Refusal("rate_limited", "too many messages", wait);
      }
      ws.data.strikes = 0;
      if (Buffer.byteLength(data) > limits.max_payload_bytes) throw new Refusal("payload_too_large", `a message may have ${limits.max_payload_bytes} bytes`);
      if (typeof data !== "string") throw new Refusal("malformed", "a message is JSON in a text frame");
      let message: unknown;
      try { message = JSON.parse(data); } catch { throw new Refusal("malformed", "that is not JSON"); }
      if (typeof message !== "object" || message === null || Array.isArray(message)) throw new Refusal("malformed", "a message is a JSON object");
      const fields = message as Record<string, unknown>;
      if (fields.id !== undefined) {
        if (!isCount(fields.id)) throw new Refusal("malformed", "id must be a whole number");
        id.id = fields.id;
      }
      if (typeof fields.type === "string") request = fields.type.slice(0, 32);
      const room = ws.data.accepted ? ws.data.room : undefined;
      handle(ws, fields, id);
      if (room) room.active = now();
    } catch (e) {
      if (!(e instanceof Refusal)) throw e;
      count(e.code);
      send(ws, { type: "error", ...id, ...(request === undefined ? {} : { request }), code: e.code, message: e.message, ...(e.retry_after_ms === undefined ? {} : { retry_after_ms: e.retry_after_ms }) });
      if (e.code === "payload_too_large") ws.close(1009, e.code);
      else if (ws.data.strikes >= limits.max_strikes) ws.close(1008, e.code);
    }
  }

  function sweep(): void {
    const at = now();
    for (const room of [...rooms.values()]) {
      if (at - room.created >= limits.room_max_age_ms) { closeRoom(room, "expired"); continue; }
      if (at - room.active >= limits.room_idle_ms) { closeRoom(room, "idle"); continue; }
      for (const [peer, ws] of [...room.pending]) {
        if (at - ws.data.joined_at < limits.pending_ttl_ms) continue;
        room.pending.delete(peer);
        outOfRoom(ws);
        send(ws, { type: "join_rejected", room: room.code, reason: "timed_out" });
        send(room.host, { type: "join_cancelled", room: room.code, peer, reason: "timed_out" });
      }
    }
    for (const ws of [...sockets]) if (!ws.data.room && at - ws.data.since >= limits.idle_socket_ms) ws.close(1000, "idle");
    forget(at);
  }

  // ----- HTTP

  function refuse(status: number, code: ErrorCode, message: string, headers: Record<string, string> = {}, retry_after_ms?: number): Response {
    count(code);
    const body: ErrorMessage = { type: "error", code, message, ...(retry_after_ms === undefined ? {} : { retry_after_ms }) };
    return Response.json(body, { status, headers: { ...headers, ...(retry_after_ms === undefined ? {} : { "retry-after": String(Math.ceil(retry_after_ms / 1000)) }) } });
  }

  const allowed = (origin: string) => (config.origins.length ? config.origins.includes(origin) : LOCAL_ORIGIN.test(origin));

  function answer(request: Request, server: Bun.Server<Client>): Response | undefined {
    const origin = request.headers.get("origin");
    const path = new URL(request.url).pathname;
    const base: Record<string, string> = { "cache-control": "no-store", "x-content-type-options": "nosniff", vary: "origin" };
    const ip = addressOf(request, server);
    const v = visitor(ip);
    const wait = v ? v.connections.take(now()) : 1000;
    if (!v || wait) return refuse(429, "rate_limited", "too many requests", base, wait);
    // A page's request always says its origin, but a load balancer that asks for the health has none.
    if (origin === null ? path !== "/v1/health" && !config.allow_missing_origin : !allowed(origin)) return refuse(403, "origin_forbidden", "pages of that origin may not use this server", base);
    if (origin !== null) base["access-control-allow-origin"] = origin;
    if (path === "/v1/health" && (request.method === "GET" || request.method === "HEAD")) return Response.json({ ok: true, v: PROTOCOL_VERSION }, { headers: base });
    if (path !== "/v1/ws") return refuse(404, "not_found", "there is nothing here: see /v1/ws and /v1/health", base);
    if (request.headers.get("upgrade")?.toLowerCase() !== "websocket") return refuse(426, "upgrade_required", "this is for a WebSocket", { ...base, upgrade: "websocket" });
    if (sockets.size + opening >= limits.max_sockets || v.sockets >= limits.max_sockets_per_ip) return refuse(503, "too_many_connections", "too many connections", base);
    const data: Client = { ip, since: now(), strikes: 0, relay_name: randomBytes(9).toString("base64url"), peer: 0, accepted: false, joined_at: 0 };
    // `open` runs within `upgrade` or after it, and counts are right in both cases.
    v.sockets += 1;
    opening += 1;
    if (server.upgrade(request, { data })) return undefined;
    v.sockets -= 1;
    opening -= 1;
    return refuse(426, "upgrade_required", "this is for a WebSocket", { ...base, upgrade: "websocket" });
  }

  const server = Bun.serve<Client>({
    hostname: config.hostname,
    port: config.port,
    maxRequestBodySize: 1024,
    fetch: answer,
    error: () => new Response(null, { status: 500 }),
    websocket: {
      // A little more than the limit, so that a message just over it gets an answer. Bun closes the socket at once for more.
      maxPayloadLength: limits.max_payload_bytes * 4,
      backpressureLimit: Math.max(256 * 1024, limits.max_payload_bytes * 8),
      closeOnBackpressureLimit: true,
      perMessageDeflate: false,
      idleTimeout: 60,
      sendPings: true,
      open(ws) { opening -= 1; sockets.add(ws); },
      message: hear,
      close(ws) {
        if (!sockets.delete(ws)) return;
        leaveRoom(ws, "disconnected");
        const v = visitors.get(ws.data.ip);
        if (v) v.sockets -= 1;
      },
    },
  });
  const timer = setInterval(sweep, config.sweep_ms);
  timer.unref();

  return {
    port: server.port!,
    hostname: config.hostname,
    sweep,
    view() {
      const at = now();
      return {
        sockets: sockets.size,
        rooms: [...rooms.values()].map((r) => ({ members: r.members.size, pending: r.pending.size, max_members: r.max_members, age_ms: at - r.created, idle_ms: at - r.active })),
        tracked_ips: visitors.size,
        refused: { ...refused },
      };
    },
    async stop() {
      clearInterval(timer);
      for (const room of [...rooms.values()]) closeRoom(room, "shutdown");
      await server.stop(true);
    },
  };
}

// ---------- the program

/** The settings of a server from flags and the environment. */
export function readOptions(args: string[], env: Record<string, string | undefined>): RendezvousOptions {
  const { values } = parseArgs({
    args,
    options: { host: { type: "string" }, port: { type: "string" }, origins: { type: "string" }, "client-ip-header": { type: "string" }, "relay-only": { type: "boolean" } },
  });
  const list = (text?: string) => (text ?? "").split(",").map((s) => s.trim()).filter(Boolean);
  const whole = (name: string, text: string | undefined): number | undefined => {
    if (text === undefined || text === "") return undefined;
    if (!/^\d+$/.test(text.trim())) throw new Error(`${name} is "${text}", but must be a whole number`);
    return Number(text);
  };
  const options: RendezvousOptions = {
    hostname: values.host ?? (env.RENDEZVOUS_HOST || "127.0.0.1"),
    port: whole("the port", values.port ?? env.RENDEZVOUS_PORT) ?? 8787,
    origins: list(values.origins ?? env.ALLOWED_ORIGINS),
    client_ip_header: values["client-ip-header"] ?? (env.CLIENT_IP_HEADER || undefined),
    relay_only: values["relay-only"] ?? ["1", "true", "yes"].includes((env.RELAY_ONLY ?? "").toLowerCase()),
    stun_urls: list(env.STUN_URLS),
  };
  const urls = list(env.TURN_URLS);
  if (env.TURN_SECRET || urls.length) options.turn = { secret: env.TURN_SECRET ?? "", urls, ttl_s: whole("TURN_TTL_S", env.TURN_TTL_S) ?? 300 };
  const limits: Partial<RendezvousLimits> = {};
  const [idle, age] = [whole("ROOM_IDLE_S", env.ROOM_IDLE_S), whole("ROOM_MAX_AGE_S", env.ROOM_MAX_AGE_S)];
  const [max_rooms, max_members] = [whole("MAX_ROOMS", env.MAX_ROOMS), whole("MAX_MEMBERS", env.MAX_MEMBERS)];
  if (idle !== undefined) limits.room_idle_ms = idle * 1000;
  if (age !== undefined) limits.room_max_age_ms = age * 1000;
  if (max_rooms !== undefined) limits.max_rooms = max_rooms;
  if (max_members !== undefined) limits.max_members = max_members;
  return { ...options, limits };
}

if (import.meta.main) {
  try {
    const options = readOptions(process.argv.slice(2), process.env);
    const server = createRendezvousServer(options);
    console.log(`rendezvous on ${server.hostname}:${server.port}, for ${options.origins?.length ? options.origins.join(", ") : "pages of this machine only (--origins names others)"}`);
    if (options.relay_only && !options.turn) console.error("--relay-only without TURN_URLS and TURN_SECRET: nobody will be able to connect");
    const stop = () => void server.stop().then(() => process.exit(0));
    process.on("SIGINT", stop);
    process.on("SIGTERM", stop);
  } catch (e) {
    console.error((e as Error).message);
    process.exit(1);
  }
}
