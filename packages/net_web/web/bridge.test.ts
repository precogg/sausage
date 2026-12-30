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
  constructor() {
    ws = this;
  }
  onmessage!: (e: { data: string }) => void;
  close() {}
}
let ws: Socket, pc: Connection;
function withGuest(
  check: (
    port: ReturnType<ReturnType<typeof createNetHost>["imports"]>,
    net: ReturnType<typeof createNetHost>,
  ) => void,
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
    expect(port.sausage_net_open(0, 6, 1, 2, 512, 1348)).toBe(1);
    ws.onmessage({
      data: JSON.stringify({
        type: "join_accepted",
        host: 1,
        peer: 2,
        ice: { relay_only: false, ice_servers: [{ urls: ["turn:localhost"] }] },
      }),
    });
    check(port, net);
  } finally {
    net.close();
    for (const k of Object.keys(env)) {
      if (previous[k]) Object.defineProperty(globalThis, k, previous[k]);
      else Reflect.deleteProperty(globalThis, k);
    }
  }
}

test("client relay policy survives a permissive rendezvous and failed ICE", () => {
  withGuest((_, net) => {
    expect(pc.config.iceTransportPolicy).toBe("relay");
    pc.connectionState = "failed";
    pc.onconnectionstatechange();
    expect(pc.connectionState).toBe("closed");
    expect(net.stats()[0].state).toBe("net.no_route");
  });
});

test("send pressure leaves sequence numbers intact and a flood leaves room for reliable packets", () => {
  withGuest((port, net) => {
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
