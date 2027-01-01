import { expect, test } from "bun:test";
import { createNetHost } from "./bridge";

// Drive the same imports as WASM, controlling bufferedAmount and ICE failure,
// neither of which is reproducible on demand over a healthy loopback link.
class Channel {
  bufferedAmount = 0;
  readyState = "open";
  frames: Uint8Array[] = [];
  onopen!: () => void;
  onmessage!: (e: { data: ArrayBuffer }) => void;
  send(frame: Uint8Array) {
    this.frames.push(frame);
  }
}
class Connection {
  channels: Channel[] = [];
  connectionState = "connecting";
  onconnectionstatechange!: () => void;
  constructor(readonly config: RTCConfiguration) {
    pc = this;
  }
  async createOffer() {
    return { type: "offer", sdp: "offer" };
  }
  async setLocalDescription() {}
  async addIceCandidate() {
    throw Error("bad candidate");
  }
  createDataChannel() {
    const dc = new Channel();
    this.channels.push(dc);
    return dc;
  }
  close() {
    this.connectionState = "closed";
  }
}
class Socket {
  send() {}
  onclose!: () => void;
  constructor() {
    ws = this;
  }
  onmessage!: (e: { data: string }) => void;
  close() {}
}
let ws: Socket, pc: Connection;
async function withLink(
  check: (
    port: ReturnType<ReturnType<typeof createNetHost>["imports"]>,
    net: ReturnType<typeof createNetHost>,
    words: Uint32Array,
  ) => void | Promise<void>,
  role: "host" | "guest" | "dial" = "guest",
) {
  const env = {
    WebSocket: Socket,
    RTCPeerConnection: Connection,
    window: { addEventListener() {}, removeEventListener() {}, setTimeout },
    location: { href: "https://example.org/?room=k7q-f2m" },
  };
  const previous = Object.getOwnPropertyDescriptors(globalThis);
  Object.assign(globalThis, env);
  const net = createNetHost({
    rendezvousUrl: "wss://example.org/v1/ws",
    relay_only: true,
  });
  try {
    const memory = new WebAssembly.Memory({ initial: 1 });
    const port = net.imports(() => memory);
    expect(port.sausage_net_online(0)).toBe(1);
    expect(port.sausage_net_online(0)).toBe(0);
    expect(
      port.sausage_net_open(
        0,
        role === "host" ? 0 : 6,
        role === "host" ? 4 : 1,
        2,
        512,
        1348,
      ),
    ).toBe(1);
    if (role === "guest")
      ws.onmessage({
        data: JSON.stringify({
          type: "join_accepted",
          host: 1,
          peer: 2,
          ice: {
            relay_only: false,
            ice_servers: [{ urls: ["turn:localhost"] }],
          },
        }),
      });
    await check(port, net, new Uint32Array(memory.buffer));
  } finally {
    net.close();
    for (const k of Object.keys(env)) {
      if (previous[k]) Object.defineProperty(globalThis, k, previous[k]);
      else Reflect.deleteProperty(globalThis, k);
    }
  }
}

test("client relay policy survives a permissive rendezvous and failed ICE", () => {
  return withLink((_, net) => {
    expect(pc.config.iceTransportPolicy).toBe("relay");
    pc.connectionState = "failed";
    pc.onconnectionstatechange();
    expect(pc.connectionState).toBe("closed");
    expect(net.stats()[0].state).toBe("net.no_route");
  });
});

test("send pressure leaves sequence numbers intact and a flood leaves room for reliable packets", () => {
  return withLink((port, net) => {
    const [ordered, loose] = pc.channels;
    ordered.onopen();
    port.sausage_net_take(1, 1, 0, 0);
    port.sausage_net_send(1, 1, 1, 1, 0, 0);
    loose.bufferedAmount = 2 * 1024 * 1024;
    port.sausage_net_send(1, 1, 1, 0, 0, 0);
    loose.bufferedAmount = 0;
    port.sausage_net_send(1, 1, 1, 0, 0, 0);
    port.sausage_net_send(1, 1, 0, 0, 0, 0);
    expect(net.stats()[0].failed_sends).toBe(1);
    expect([...loose.frames[0]]).toEqual([1, 0, 1, 0, 0, 0, 1, 0, 0, 0]);
    expect([...loose.frames[1]]).toEqual([0, 0, 0, 0, 0, 0, 1, 0, 0, 0]);
    for (let i = 0; i < 10000; i++)
      loose.onmessage({ data: new Uint8Array([0, 2]).buffer });
    expect(net.stats()[0].dropped).toBe(9520);
    ordered.onmessage({ data: new Uint8Array([1, 1]).buffer });
    expect(net.stats()[0].peers).toBe(1);
    for (let i = 0; i < 481; i++) port.sausage_net_take(1, 1, 0, 0);
    expect(port.sausage_net_peek(1, 0)).toBe(0);
  });
});

function accept(id: number, open = true) {
  ws.onmessage({
    data: JSON.stringify({
      type: "peer_accepted",
      peer: id,
      ice: { relay_only: true, ice_servers: [{ urls: ["turn:localhost"] }] },
    }),
  });
  if (open) pc.channels[0].onopen();
  return pc;
}
function packet(peer: Connection, after?: number, seq = 1) {
  const frame = new Uint8Array(10);
  frame[1] = after === undefined ? 1 : 0;
  const header = new DataView(frame.buffer);
  header.setUint32(2, after ?? 0, true);
  header.setUint32(6, seq, true);
  peer.channels[after === undefined ? 0 : 1].onmessage({ data: frame.buffer });
}

test("future sequences and a reliable flood cannot starve another guest", () =>
  withLink((port, net, w) => {
    const noisy = accept(2),
      good = accept(3);
    function read(kind: number, id: number, action = 1) {
      expect(port.sausage_net_peek(1, 0)).toBe(kind);
      expect(w[0]).toBe(id);
      port.sausage_net_take(1, action, 128, 10);
    }
    read(1, 2);
    read(1, 3);
    for (let i = 1; i <= 34; i++) {
      packet(noisy, 0xffffffff, i);
      read(3, 2, 2);
      expect(w[9]).toBe(Math.min(i - 1, 32));
    }
    expect(net.stats()[0].dropped).toBe(2);
    packet(good, 1);
    read(3, 3, 2);
    expect(w[9]).toBe(0);
    packet(good);
    read(3, 3);
    read(3, 3);
    for (let i = 0; i < 512; i++) packet(noisy);
    packet(good);
    read(2, 2);
    read(3, 3);
    expect(net.stats()[0].peers).toBe(1);
    expect(good.connectionState).not.toBe("closed");
  }, "host"));

test("global pressure evicts the largest holder", () =>
  withLink((port, net, w) => {
    const a = accept(2),
      b = accept(3),
      c = accept(4);
    for (let i = 0; i < 3; i++) port.sausage_net_take(1, 1, 0, 0);
    for (let i = 0; i < 256; i++) packet(a);
    for (let i = 0; i < 255; i++) packet(b);
    packet(c);
    packet(c);
    expect(a.connectionState).toBe("closed");
    expect(net.stats()[0].peers).toBe(2);
    let delivered = 0;
    while (port.sausage_net_peek(1, 0)) {
      if (w[0] === 4) delivered++;
      port.sausage_net_take(1, 1, 128, 10);
    }
    expect(delivered).toBe(2);
  }, "host"));

test("one failed negotiation and one rejected candidate leave a healthy host connected", () =>
  withLink(async (port, net) => {
    const good = accept(2),
      bad = accept(3, false);
    bad.connectionState = "failed";
    bad.onconnectionstatechange();
    ws.onmessage({
      data: JSON.stringify({
        type: "signal",
        from: 2,
        kind: "ice",
        candidate: "invalid",
      }),
    });
    await Bun.sleep(0);
    expect(net.stats()[0]).toMatchObject({
      state: "connected",
      peers: 1,
      peer_failures: 1,
      last_failed_peer: 3,
    });
    good.connectionState = "failed";
    good.onconnectionstatechange();
    expect(net.stats()[0].state).toBe("disconnected");
  }, "host"));

for (const reason of [
  "join_rejected",
  "room_full",
  "room_not_found",
  "net.signaling_closed",
  "net.no_route",
]) {
  test("failed dial yields one disconnect and closed info for " + reason, () =>
    withLink((port, net, w) => {
      if (reason === "net.signaling_closed") ws.onclose();
      else
        ws.onmessage({
          data: JSON.stringify(
            reason === "net.no_route"
              ? {
                  type: "join_accepted",
                  host: 1,
                  ice: { relay_only: true, ice_servers: [] },
                }
              : reason === "join_rejected"
                ? { type: reason }
                : { type: "error", code: reason },
          ),
        });
      ws.onclose();
      port.sausage_net_info(1, 0);
      expect(w[0]).toBe(0);
      expect(port.sausage_net_peek(1, 0)).toBe(2);
      expect(w[0]).toBe(1);
      port.sausage_net_take(1, 1, 0, 0);
      expect(port.sausage_net_peek(1, 0)).toBe(0);
      expect(net.stats()[0].state).toContain(reason);
    }, "dial"),
  );
}

test("held payloads are bounded by bytes before the packet limit", () =>
  withLink((port, net, words) => {
    const [ordered, loose] = pc.channels;
    ordered.onopen();
    port.sausage_net_take(1, 1, 0, 0);
    for (let seq = 1; seq <= 17; seq++) {
      const data = new ArrayBuffer(65536);
      const header = new DataView(data);
      header.setUint32(2, 1, true);
      header.setUint32(6, seq, true);
      loose.onmessage({ data });
      port.sausage_net_take(1, 2, 0, 0);
    }
    expect(net.stats()[0].dropped).toBe(1);
    packet(pc);
    expect(port.sausage_net_peek(1, 0)).toBe(3);
    expect(words[9]).toBe(16);
    port.sausage_net_take(1, 1, 0, 8);
    for (let seq = 1; seq <= 16; seq++) {
      expect(port.sausage_net_peek(1, 0)).toBe(3);
      expect(words[6]).toBe(seq);
      port.sausage_net_take(1, 1, 0, 65536);
    }
    expect(port.sausage_net_peek(1, 0)).toBe(0);
  }));
