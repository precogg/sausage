import type {
  ClientMessage,
  ServerMessage,
  Ice,
  SignalBody,
} from "../../../tools/rendezvous";
export { createHiddenTickDriver } from "./worker";

type Options = {
  rendezvousUrl: string;
  relay_only?: boolean;
  accept?: (room: string, peer: number, name: string) => boolean;
  timeoutMs?: number;
};
type Peer = {
  id: number;
  pc: RTCPeerConnection;
  ordered: RTCDataChannel;
  loose: RTCDataChannel;
  up: boolean;
  closing: boolean;
  timeout: number;
  tx: Uint32Array;
  seq: Uint32Array;
  rx: Uint32Array;
  last: Uint32Array;
  signals: Promise<void>;
  pending: number;
  queued: number;
  bytes: number;
  held: Arrival[];
  heldBytes: number;
};
type Arrival = {
  kind: number;
  peer: Peer;
  channel: number;
  mode: number;
  after: number;
  seq: number;
  data: Uint8Array;
};
const maxFrame = 65536,
  maxBytes = 2 * 1024 * 1024;
const encoder = new TextEncoder(),
  decoder = new TextDecoder();
function code(text: string) {
  const room = text.toUpperCase().replace(/[\s-]/g, "");
  return text.length <= 32 && /^[23456789ABCDEFGHJKMNPQRSTVWXYZ]{6}$/.test(room)
    ? room
    : "";
}

function openSocket(
  options: Options,
  room: string,
  max: number,
  channels: number,
  limit: number,
  looseMax: number,
  notify: (event: number, room: string) => void,
) {
  const ws = new WebSocket(options.rendezvousUrl);
  const host = !room;
  let host_token = "",
    closed = false;
  const peers = new Map<number, Peer>();
  const admitting = new Set<number>();
  const inbox: Arrival[] = [];
  // Keep accounting until the last packet drains, even after a remote FIN.
  const holders = new Set<Peer>();
  let bytes = 0,
    packets = 0,
    dialConnected = false,
    dialFailed = false;
  const peerLimit = host && max > 1 ? limit / 2 : limit;
  const peerBytes = host && max > 1 ? maxBytes / 2 : maxBytes;
  const stats = {
    peers: 0,
    channels,
    sent: 0,
    received: 0,
    bytes_sent: 0,
    bytes_received: 0,
    dropped: 0,
    failed_sends: 0,
    peer_failures: 0,
    last_failed_peer: 0,
    relay_only: !!options.relay_only,
    room,
    state: "opening",
  };
  function post(msg: ClientMessage) {
    if (closed || ws.readyState !== WebSocket.OPEN) return;
    if (ws.bufferedAmount > maxBytes) {
      close("net.backpressure");
      return;
    }
    ws.send(JSON.stringify(msg));
  }
  const ping = setInterval(() => post({ type: "ping" }), 20000);
  function close(state = "closed") {
    if (closed) return;
    closed = true;
    dialFailed = !host && !dialConnected && state !== "closed";
    clearInterval(ping);
    for (const p of peers.values()) end(p);
    ws.close();
    stats.state = state;
  }
  function event(peer: Peer, kind: number) {
    inbox.push({
      peer,
      kind,
      channel: 0,
      mode: 1,
      after: 0,
      seq: 0,
      data: new Uint8Array(),
    });
  }
  function release(p: Peer, n: number) {
    bytes -= n;
    packets--;
    p.bytes -= n;
    if (!--p.queued) holders.delete(p);
  }
  function clearHeld(p: Peer) {
    for (const item of p.held) release(p, item.data.length);
    stats.dropped += p.held.length;
    p.held.length = p.heldBytes = 0;
  }
  function purge(p: Peer) {
    clearHeld(p);
    for (let i = inbox.length - 1; i >= 0; i--) {
      const item = inbox[i];
      if (item.peer !== p || item.kind !== 3) continue;
      release(p, item.data.length);
      stats.dropped++;
      inbox.splice(i, 1);
    }
  }
  function reserve(p: Peer, n: number, reliable: boolean) {
    const slots = reliable ? 0 : 32,
      spare = reliable ? 0 : maxFrame;
    if (p.queued >= peerLimit - slots || p.bytes + n > peerBytes - spare) {
      if (reliable) {
        purge(p);
        end(p);
      }
      return false;
    }
    if (!reliable && (packets >= limit - slots || bytes + n > maxBytes - spare))
      return false;
    while (packets >= limit || bytes + n > maxBytes) {
      const bySize = bytes + n > maxBytes;
      let largest = p;
      for (const owner of holders) {
        if (
          bySize ? owner.bytes > largest.bytes : owner.queued > largest.queued
        )
          largest = owner;
      }
      purge(largest);
      end(largest);
      if (largest === p) return false;
    }
    holders.add(p);
    packets++;
    bytes += n;
    p.queued++;
    p.bytes += n;
    return true;
  }
  function disconnected(p: Peer) {
    if (!p.up) return;
    p.up = false;
    stats.peers--;
    event(p, 2);
    if (!stats.peers) stats.state = host ? "listening" : "disconnected";
  }
  function end(p: Peer, kick = true) {
    if (!peers.delete(p.id)) return;
    clearTimeout(p.timeout);
    disconnected(p);
    clearHeld(p);
    p.pc.close();
    if (!closed && host && kick)
      post({ type: "kick", room, host_token, peer: p.id });
  }
  function fail(p?: Peer, id = p?.id ?? 1) {
    if (closed || (p && !peers.has(id))) return;
    const established = p?.up || p?.closing;
    stats.peer_failures++;
    stats.last_failed_peer = id;
    if (p) end(p);
    else if (host) post({ type: "kick", room, host_token, peer: id });
    const state = established ? "disconnected" : "net.no_route";
    if (!host) close(state);
    else if (!stats.peers) stats.state = state;
  }
  function drop(id: number) {
    const p = peers.get(id);
    if (!p?.up) return;
    p.closing = true;
    purge(p);
    disconnected(p);
    // An ordered FIN follows all prior reliable data. The reader closes
    // its connection on FIN, acknowledging receipt by closing the stream.
    try {
      p.ordered.send("fin");
    } catch {
      end(p);
      return;
    }
    p.timeout = window.setTimeout(() => end(p), 3000);
  }
  function incoming(peer: Peer, reliable: boolean, raw: unknown) {
    if (!peer.up) return;
    if (reliable && raw === "fin") {
      end(peer);
      return;
    }
    if (
      !(raw instanceof ArrayBuffer) ||
      raw.byteLength < 2 ||
      raw.byteLength > maxFrame
    ) {
      stats.dropped++;
      return;
    }
    const view = new DataView(raw),
      channel = view.getUint8(0),
      mode = view.getUint8(1);
    const head = mode === 0 ? 10 : 2;
    if (
      channel >= channels ||
      mode > 2 ||
      reliable !== (mode === 1) ||
      raw.byteLength < head ||
      (mode === 2 && raw.byteLength > looseMax + 2)
    ) {
      stats.dropped++;
      return;
    }
    const data = new Uint8Array(raw, head);
    if (!reserve(peer, data.length, reliable)) {
      stats.dropped++;
      return;
    }
    inbox.push({
      kind: 3,
      peer,
      channel,
      mode,
      data,
      after: mode === 0 ? view.getUint32(2, true) : 0,
      seq: mode === 0 ? view.getUint32(6, true) : 0,
    });
  }
  function take(action: number, into: Uint8Array) {
    if (dialFailed) {
      dialFailed = false;
      return;
    }
    const item = inbox.shift()!;
    if (item.kind !== 3) return;
    const { peer: p, channel: c, mode, seq, data } = item;
    if (
      action === 2 &&
      p.up &&
      p.held.length < 32 &&
      p.heldBytes + data.length <= 1024 * 1024
    ) {
      p.held.push(item);
      p.heldBytes += data.length;
      return;
    }
    release(p, data.length);
    if (action !== 1) {
      stats.dropped++;
      return;
    }
    if (mode === 1) {
      p.rx[c]++;
      const ready: Arrival[] = [];
      for (let i = p.held.length - 1; i >= 0; i--) {
        const h = p.held[i];
        if (h.channel === c && h.after <= p.rx[c]) {
          p.heldBytes -= h.data.length;
          ready.push(...p.held.splice(i, 1));
        }
      }
      inbox.unshift(...ready.sort((a, b) => a.seq - b.seq));
    } else if (mode === 0) p.last[c] = seq;
    if (data.length <= into.length) into.set(data);
    else stats.dropped++;
    stats.received++;
    stats.bytes_received += data.length;
  }
  function send(id: number, c: number, mode: number, data: Uint8Array) {
    const head = mode === 0 ? 10 : 2;
    let found = false;
    for (const p of peers.values()) {
      if (!p.up || (id && p.id !== id)) continue;
      found = true;
      const dc = mode === 1 ? p.ordered : p.loose;
      if (
        c >= channels ||
        data.length + head > maxFrame ||
        (mode === 2 && data.length > looseMax) ||
        dc.bufferedAmount + head + data.length > maxBytes
      ) {
        stats.failed_sends++;
        continue;
      }
      const frame = new Uint8Array(head + data.length);
      frame.set([c, mode]);
      if (mode === 0) {
        const v = new DataView(frame.buffer);
        v.setUint32(2, p.tx[c], true);
        v.setUint32(6, p.seq[c] + 1, true);
      }
      frame.set(data, head);
      try {
        dc.send(frame);
      } catch {
        stats.failed_sends++;
        continue;
      }
      if (mode === 1) p.tx[c]++;
      if (mode === 0) p.seq[c]++;
      stats.sent++;
      stats.bytes_sent += data.length;
    }
    if (!found) stats.failed_sends++;
  }
  function signal(p: Peer, body: SignalBody) {
    if (peers.get(p.id) === p)
      post({ type: "signal", room, to: p.id, ...body });
  }
  async function describe(p: Peer, kind: "offer" | "answer") {
    const desc =
      kind === "offer" ? await p.pc.createOffer() : await p.pc.createAnswer();
    await p.pc.setLocalDescription(desc);
    signal(p, { kind, sdp: desc.sdp! });
  }
  function accepted(id: number, ice: Ice) {
    stats.relay_only ||= ice.relay_only;
    if (
      stats.relay_only &&
      !ice.ice_servers.some((s) => s.urls.some((u) => /^turns?:/i.test(u)))
    ) {
      fail(undefined, id);
      return;
    }
    const pc = new RTCPeerConnection({
      iceServers: ice.ice_servers,
      iceTransportPolicy: stats.relay_only ? "relay" : "all",
    });
    const counters = () => new Uint32Array(channels);
    const p: Peer = {
      id,
      pc,
      up: false,
      closing: false,
      tx: counters(),
      seq: counters(),
      rx: counters(),
      last: counters(),
      pending: 0,
      queued: 0,
      bytes: 0,
      held: [],
      heldBytes: 0,
      signals: Promise.resolve(),
      ordered: pc.createDataChannel("ordered", {
        negotiated: true,
        id: 0,
        ordered: true,
      }),
      loose: pc.createDataChannel("loose", {
        negotiated: true,
        id: 1,
        ordered: false,
        maxRetransmits: 0,
      }),
      timeout: window.setTimeout(() => fail(p), options.timeoutMs ?? 15000),
    };
    peers.set(id, p);
    for (const dc of [p.ordered, p.loose]) {
      dc.binaryType = "arraybuffer";
      dc.onopen = () => {
        if (
          peers.has(id) &&
          !p.up &&
          !p.closing &&
          p.ordered.readyState === "open" &&
          p.loose.readyState === "open"
        ) {
          clearTimeout(p.timeout);
          p.up = true;
          if (!host) dialConnected = true;
          stats.peers++;
          stats.state = "connected";
          event(p, 1);
        }
      };
      dc.onmessage = (e) => incoming(p, dc === p.ordered, e.data);
      dc.onclose = () => (p.up || p.closing ? end(p) : fail(p));
    }
    pc.onconnectionstatechange = () => {
      if (pc.connectionState === "failed" && peers.has(id)) fail(p);
    };
    pc.onicecandidate = ({ candidate: c }) => {
      if (stats.relay_only && c?.candidate && c.type !== "relay") return;
      if (c)
        signal(p, {
          kind: "ice",
          candidate: c.candidate,
          sdp_mid: c.sdpMid,
          sdp_m_line_index: c.sdpMLineIndex,
        });
    };
    if (host)
      p.signals = describe(p, "offer").catch(() => {
        if (peers.has(id)) fail(p);
      });
  }
  ws.onopen = () =>
    post(
      host
        ? { type: "create_room", max_members: max + 1 }
        : { type: "join", room },
    );
  ws.onclose = () => close("net.signaling_closed");
  ws.onmessage = ({ data }) => {
    if (closed) return;
    const msg: ServerMessage = JSON.parse(data);
    switch (msg.type) {
      case "room_created":
        stats.room = room = msg.room;
        host_token = msg.host_token;
        stats.relay_only ||= msg.relay_only;
        stats.state = "listening";
        notify(2, room);
        break;
      case "join_request": {
        const accept =
          peers.size + admitting.size < max &&
          inbox.length < limit + max &&
          (options.accept?.(room, msg.peer, msg.name) ?? true);
        if (accept) admitting.add(msg.peer);
        post({
          type: accept ? "accept" : "reject",
          id: msg.peer,
          room,
          host_token,
          peer: msg.peer,
        });
        break;
      }
      case "join_cancelled":
        admitting.delete(msg.peer);
        break;
      case "peer_accepted":
      case "join_accepted":
        admitting.delete(msg.peer);
        if (!host) notify(3, room);
        try {
          accepted(msg.type === "peer_accepted" ? msg.peer : msg.host, msg.ice);
        } catch {
          fail(undefined, msg.type === "peer_accepted" ? msg.peer : msg.host);
        }
        break;
      case "signal": {
        const p = peers.get(msg.from);
        if (!p) break;
        if (++p.pending > 64) {
          fail(p);
          break;
        }
        p.signals = p.signals
          .then(async () => {
            if (!peers.has(p.id)) return;
            if (msg.kind === "ice")
              await p.pc
                .addIceCandidate({
                  candidate: msg.candidate,
                  sdpMid: msg.sdp_mid,
                  sdpMLineIndex: msg.sdp_m_line_index,
                })
                .catch(() => {}); // ICE can still succeed via another candidate.
            else {
              await p.pc.setRemoteDescription({ type: msg.kind, sdp: msg.sdp });
              if (msg.kind === "offer") await describe(p, "answer");
            }
          })
          .catch(() => {
            if (peers.has(p.id)) fail(p);
          })
          .finally(() => p.pending--);
        break;
      }
      case "peer_left": {
        const p = peers.get(msg.peer);
        if (p) end(p, false);
        break;
      }
      case "room_closed":
        notify(4, room);
        close("room_closed");
        break;
      case "join_rejected":
        close(msg.type);
        break;
      case "kicked":
        close(
          stats.relay_only && stats.state === "opening"
            ? "net.no_route"
            : msg.type,
        );
        break;
      case "error":
        if (msg.request === "accept" && msg.id) admitting.delete(msg.id);
        if (!host || msg.request === "create_room") close("net." + msg.code);
        break;
    }
  };
  function peek(w: Uint32Array) {
    if (dialFailed) {
      w.fill(0);
      w[0] = 1;
      return 2;
    }
    if (!inbox.length) return 0;
    const { kind, peer: p, channel: c, mode, after, seq, data } = inbox[0];
    w.set([
      p.id,
      c,
      data.length,
      channels,
      mode,
      after,
      seq,
      p.rx[c],
      p.last[c],
      p.held.length,
    ]);
    return kind;
  }
  return {
    stats,
    max,
    get closed() {
      return closed;
    },
    close,
    drop,
    peek,
    take,
    send,
  };
}

export function createNetHost(options: Options) {
  const links = new Map<number, ReturnType<typeof openSocket>>();
  const events: { event: number; room: string }[] = [];
  let next = 1;
  function notify(event: number, room: string) {
    if (events.length === 64) events.shift();
    events.push({ event, room });
  }
  const invitation = code(
    new URL(location.href).searchParams.get("room") ?? "",
  );
  if (invitation) notify(1, invitation);
  function close() {
    for (const l of links.values()) l.close();
    links.clear();
    window.removeEventListener("pagehide", close);
  }
  window.addEventListener("pagehide", close);
  function imports(memory: () => WebAssembly.Memory) {
    const bytes = (at: number, n: number) =>
      new Uint8Array(memory().buffer, at >>> 0, Number(n));
    const words = (at: number, n: number) =>
      new Uint32Array(memory().buffer, at >>> 0, n);
    return {
      sausage_net_open(
        at: number,
        n: number,
        max: number,
        channels: number,
        limit: number,
        loose: number,
      ) {
        const room = code(decoder.decode(bytes(at, n)));
        if (
          (Number(n) && !room) ||
          max < 1 ||
          max > 249 ||
          channels < 1 ||
          channels > 256 ||
          links.size >= 16 ||
          next > 0x7fffffff
        )
          return 0;
        try {
          links.set(
            next,
            openSocket(options, room, max, channels, limit, loose, notify),
          );
          return next++;
        } catch {
          return 0;
        }
      },
      sausage_net_leave(at: number, n: number) {
        const room = decoder.decode(bytes(at, n));
        for (const [id, link] of links)
          if (link.stats.room === room) {
            link.close();
            links.delete(id);
          }
      },
      sausage_net_close(id: number) {
        links.get(id)?.close();
        links.delete(id);
      },
      sausage_net_links(at: number) {
        words(at, links.size).set([...links.keys()]);
        return links.size;
      },
      sausage_net_info(id: number, at: number) {
        const l = links.get(id);
        if (!l || l.closed) words(at, 4).fill(0);
        else words(at, 4).set([1, l.stats.peers, l.max, l.stats.failed_sends]);
      },
      sausage_net_inspect(id: number, at: number, n: number) {
        const l = links.get(id);
        return l
          ? encoder.encodeInto(JSON.stringify(l.stats), bytes(at, n)).written
          : 0;
      },
      sausage_net_online(at: number) {
        const e = events.shift();
        if (!e) return 0;
        encoder.encodeInto(e.room, bytes(at, 6));
        return e.event;
      },
      sausage_net_peek(id: number, at: number) {
        return links.get(id)?.peek(words(at, 10)) ?? 0;
      },
      sausage_net_take(id: number, action: number, at: number, n: number) {
        links.get(id)?.take(action, bytes(at, n));
      },
      sausage_net_send(
        id: number,
        peer: number,
        c: number,
        mode: number,
        at: number,
        n: number,
      ) {
        links.get(id)?.send(peer, c, mode, bytes(at, n));
      },
      sausage_net_drop(id: number, peer: number) {
        links.get(id)?.drop(peer);
      },
    };
  }
  return {
    imports,
    close,
    stats: () => Array.from(links, ([link, l]) => ({ link, ...l.stats })),
  };
}
