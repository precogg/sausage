# Browser rooms

Use one host per WebAssembly instance. The rendezvous URL includes the v1 path. A shipped game on HTTPS needs WSS. The callback can reject a join before either side learns ICE candidates. A name carries no proof of identity.

```ts
import { createNetHost, createHiddenTickDriver } from "./web/bridge";

const net = createNetHost({
  rendezvousUrl: "wss://example.org/v1/ws",
  relay_only: false,
  timeoutMs: 15000,
  accept: (room, peer, name) => true,
});
const env = { ...otherImports, ...net.imports(() => program.memory) };
const program = (await WebAssembly.instantiate(module, { env })).exports;
program.__wasm_call_ctors?.();
const handle = program.sausage_start();
const stopHidden = createHiddenTickDriver(now => program.sausage_tick(handle, now), 60);
```

Supply the live memory accessor so growth is safe. Call `sausage_frame` from animation frames only while visible. Replace any other hidden timer with this driver. The driver starts a Blob worker while hidden, allows one pending wakeup, and returns a stop function. The callback runs in the page with a `performance.now()` timestamp in milliseconds. Allow Blob workers in CSP. No shared memory or isolation headers are required.

On teardown stop the frame loop, call `stopHidden()`, then `program.sausage_stop(handle)` and `net.close()` in a finally block. Both JS helpers also clean up on pagehide. After a trap skip further calls into WASM.

## Blood

Provide `std.Unsafe`, then `net_web.Port`, then `net_web.Sockets` and `net_web.Online`. Give `platform.NetOver(link)` to the game. A link owns one WebSocket and one room. Use port 0. Two logical channels suffice for netcode.

- `platform.Sockets.host(0u16, 14u32, 2u32)` listens. Share the code from `net_web.stats(link).room` or `net_web.room(event.lobby)` on `LobbyCreated`.
- `?room=K7QF2M` yields one `JoinRequested`. Dial with `platform.Sockets.connect("room:K7QF2M", 0u16, 2u32)`. Poll until `Connected`. Up to 16 links may be open. Close each with `platform.Sockets.close(link)`.
- Storefront searches, metadata, presence and overlays are unsupported. Requests that can fail report `online.unsupported`. Other queries give false or empty results. Room ids encode six ASCII bytes. Accounts are unknown.
- `net.stats()` returns snapshots by link. Blood exposes `Stats.text()`, `std.json.encode(stats)` and `Stats.problem()`. Watch `state` during setup. Either end can require TURN locally, and the rendezvous can require it for everyone. Missing or unreachable TURN in this mode gives `net.no_route`. A failed dial yields one `Disconnected` for peer 1 with `info.open == 0`. Read the diagnostic before releasing the link. A host tracks `peer_failures` and `last_failed_peer` separately from the link state.
- The two negotiated streams carry Steam's two-byte channel and mode header. Sequenced packets add the prior reliable count and sequence number as little-endian u32s. Each frame fits 65,536 bytes including the header. Unordered payloads are limited to `platform.MAX_UNORDERED`. Send pressure above 2 MiB per stream increments failed sends. Each link buffers at most 512 packets and 2 MiB of payload, with room reserved for reliable packets and separate bounded connection events. On multi-peer hosts each peer can occupy at most half the packet and byte budget. Each peer can hold up to 32 packets and 1 MiB waiting for reliable barriers. Reliable overflow disconnects the largest holder of the exhausted resource.
- A frozen host may still have the match. After `netcode.host_silent`, keep the ticket private and reconnect with a new link and guest. A closed room signals `ServersChanged` with `problem == "room_closed"`. End that match.

## Proof

Run `bun tools/net_web_proof.ts` from the workspace root on Linux with Bun, Blood, wasm-ld, Xvfb, Chrome and Firefox. Set `CHROME` for an alternate executable. With coturn on PATH or `TURNSERVER` set to its executable, the proof repeats the two-tab contract over a local relay with direct candidates disabled. The proof requires coturn unless you explicitly pass `--allow-no-turn`. The missing-relay test always runs. Set `NET_WEB_LONG=1` for 36,000 worker periods per browser. The default measures 300 periods. Each distinct 60 Hz slot counts once, within half a period of its target. The freeze test pauses host ticks while WebRTC continues. The discard test closes the host tab.
