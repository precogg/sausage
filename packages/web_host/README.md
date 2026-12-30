# web_host

Build the browser module with `bun tools/build_web_runtime.ts`. Ship `dist/sausage.js` alongside the game's WASM, packs and manifest. The page needs a canvas sized with CSS. Call `await start(canvas, "game.json")` from the module. The manifest URLs resolve relative to the manifest.

```json
{"wasm":"game.wasm","packs":[{"id":"boot","url":"boot.patty"}]}
```

List the full required pack closure. The game supplies its build identity to `Session.open`, which validates and mounts the bytes. Provide `assets.Memory(session.memory.handle)` and `assets.SyncLoader(session.loader.handle)` for asset reads. Use `web_host.Input`, `Window` and `Host` with `session.handle`, and `web_host.Random` under `web_host.Browser`. Poll input once per step to refresh window size, focus, pointer lock and controllers. Resize the GPU surface before drawing when the pixel dimensions change. Call `session.publish(gpu, start_ms)` after each step to drain asynchronous errors. Stats retain the latest nonempty error batch and a cumulative count.

Each start owns one device and one WASM instance. The returned `stop()` is idempotent and runs automatically on pagehide. Stop before starting again. The hidden-tab timer is subject to browser throttling.

Browser input uses physical USB HID codes. A lock request takes effect on the next mouse press. Cursor state reports the actual lock separately from the requested mode. Clipboard, native window management, custom cursors and native key labels are unavailable.
