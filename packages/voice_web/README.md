# Browser microphone capture

Use one host per WASM instance. `packages/web_host` wires `createVoiceHost()` automatically when bundled via `bun tools/build_web_runtime.ts`.

In `web_app/src/main.blood`:

1. Provide `std.Unsafe`, then `voice_web.Port`, then `voice_web.Browser`, then `voice_web.Mic`.
2. Pair with `voice.PcmCodec(codec_box)` (from `packages/voice`) for `voice.Codec`.
3. Open a link with `voice.CHANNELS` (4) channels over `net_web.Sockets`.

`Mic.open` starts `getUserMedia` asynchronously (never blocks WASM). While permission is pending, `Mic.drain` returns `0` and `Mic.status` reports `.Open`. If permission is denied or the capture track ends, `Mic.status` transitions to `.Lost` so `voice.Session` closes the mic and emits `VoiceEvent.MicLost`.

Inspect live capture state via `voice_web.stats()` in Blood or `window.sausage.voice()` in the browser console.
