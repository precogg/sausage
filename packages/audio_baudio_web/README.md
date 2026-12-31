# Browser stereo output

Use one host per WASM instance. Bundle [the bridge](web/bridge.ts) for a modern
browser and merge its imports into the same `env` as the other browser services.
The accessor must return the current memory after a WASM memory growth.

```ts
const audio = createAudioHost();
Object.assign(env, audio.imports(() => program.memory));
const instance = await WebAssembly.instantiate(module, { env });
program = instance.exports;
program.__wasm_call_ctors?.();
const handle = program.sausage_start();
```

In the entry package provide `std.Unsafe`, then `audio_baudio_web.Port`, then
`audio_baudio_web.Browser`. Open one linear `audio_baudio_web.Output` at startup.
Provide `audio_baudio_web.Live(output.mixer.handle)` around game calls and call
`output.pump()?` each frame. See [the example](../../examples/sandbox_audio_web/src/exports.blood).
Call `output.close()` in `sausage_stop`. In the JS shutdown path, including traps,
call `await audio.close()` to wait for context teardown. Closing is idempotent.

The first pump queues up to 2,304 stereo frames (48 ms) before playback.
Once full, the mixer waits for the worklet to consume frames. Click, pointer
or key input unlocks playback. A UI may also call `await audio.resume()` from
a user gesture. The browser converts the 48 kHz graph to the device rate.
Use HTTPS or localhost and allow Blob modules in the page's content policy.

`output.stats()` supports `.text()` and `std.json.encode`. The JS `audio.stats()`
includes the context state and asynchronous errors. Queued frames include
messages in flight. Underruns count short output quanta and overruns count
truncated input blocks. The optional callback to `createAudioHost` copies
consumed stereo samples for tests. Omit it during normal playback.

Run `bun tools/audio_web_proof.ts` on Linux with Rust's wasm-ld, Chrome for
Testing (`CHROME` overrides the local path), Firefox, Xvfb and xdotool. The
proof deliberately drains blocks for alignment with native PCM, then checks
partial refills of a looping voice at animation-frame cadence.
