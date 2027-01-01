# web_host

Build the browser module with `bun tools/build_web_runtime.ts`. Ship `dist/sausage.js` alongside the game's WASM, packs and manifest. The page needs a canvas sized with CSS. Call `await start(canvas, "game.json")` from the module. The manifest URLs resolve relative to the manifest.

```json
{"game_id":"my_game","wasm":"game.wasm","packs":[{"id":"boot","url":"boot.patty"}],"optional":[{"id":"extra","url":"extra.patty"}]}
```

`game_id` has to be the game's own id. It names the database of the saves, and without it every save is refused. `optional` lists the packs that the game may fetch later, with their patches.

List the full required pack closure. The game supplies its build identity to `Session.open`, which validates and mounts the bytes. Provide `assets.Memory(session.memory.handle)` and `assets.SyncLoader(session.loader.handle)` for asset reads. Use `web_host.Input`, `Window` and `Host` with `session.handle`, and `web_host.Random` under `web_host.Browser`. Poll input once per step to refresh window size, focus, pointer lock and controllers. Resize the GPU surface before drawing when the pixel dimensions change. Call `session.publish(gpu, start_ms)` after each step to drain asynchronous errors. Stats retain the latest nonempty error batch and a cumulative count.

Each start owns one device and one WASM instance. The returned `stop()` is idempotent and runs automatically on pagehide. Stop before starting again. The hidden-tab timer is subject to browser throttling.

Browser input uses physical USB HID codes. A lock request takes effect on the next mouse press. Cursor state reports the actual lock separately from the requested mode. Clipboard, native window management, custom cursors and native key labels are unavailable.

## Saves and options

The page reads all saves and options from IndexedDB before the game starts. Provide `web_host.SaveStore(session.storage)` and `web_host.OptionStore(session.storage)`. Both write behind the game:

- `SaveManager.poll` reports how a save ended, as with every other store. Do not tell the player that a save is done before that.
- After `options.save`, call `options.still_saving()` once a frame until it returns false. It fails with `options.not_saved` when the write came to nothing. Without `packages/options`, use `platform.OptionStore.poll_status`.
- `.Ok` means that the browser has committed the record and the backup in one transaction. A write that fails, for example because the disk is full, leaves both as they were. The reason starts with `web.storage_full`, `web.storage_busy` or `web.storage_failed`.
- A record that is damaged or missing is recovered from its backup. `SaveManager.load` returns the usual warning, and `Session.storage_view` has `web.storage_recovered`. A damaged record never replaces a good backup, and neither does a save that was already damaged when the game wrote it, such as a bad import.

A write that is still pending when the player closes the page may be lost. `SaveManager.drain` cannot wait for it, since the browser ends a write only between two frames. Save at checkpoints, not at the end.

One tab owns the saves, by a Web Lock. A second tab waits one second for the lock, as after a reload, and then runs with `second_copy()` true and all its writes refused. It stays so when the first tab closes, because what it has read may be old: the player has to reload it. `sausage.storage()` tells the page about this: `owner`, `refusal`, `pending`, and `contested` in the owner when another tab has started the game. In a browser without Web Locks nothing is written.

Browsers can delete what a site has stored. Offer `Session.export_slot` with `Session.download`, which gives the player the same bytes as a `.sav` file. `SaveManager.put` takes them back.

## Optional packs

`session.fetch_pack("extra")` starts to fetch a pack and what has to come with it, and returns at once. Call `session.poll_packs()` between two steps. It mounts a pack that has come, or returns the `core.Diagnostic` that says why it was refused. A refused pack changes nothing, and the next request goes past the browser's cache. The check of a pack runs in one frame and hashes every byte, so keep optional packs small or mount them behind a loading screen. In a game with other players, do not call `poll_packs` during a session unless the pack is cosmetic.

For the portable API, provide `web_host.Delivery(session.delivery)` under `assets.Memory(session.memory.handle)`. A manifest with just boot under `packs` starts without fetching anything under `optional`. Keep required packs and their patches under `packs`.

Ask for optional packs with `content.Delivery.request_pack(id, priority)`. Call `session.poll_packs()` between frames to start queued downloads, apply cancellations, update byte counts and mount arrivals. The highest priority request goes first, with dependencies and patches fetched in parallel. Read changes with `content.Delivery.poll` or inspect `content.view()`. A failed request reports `Corrupt` with a diagnostic in the pack status. Request it again to retry.

## Fingers

After `platform.Input.take_touches(true)` the page gives touches and pens that touch as `InputFrame.touch`, with `points` (CSS pixels to those of the canvas) and `safe`. Without it the first finger is the left mouse button. Poll with `session.poll_after(waiting, ticked)`: `waiting` is the frame that no tick has had yet, and `ticked` says whether one ran since the last poll. What has no room stays in the page for the next poll. `Input.poll()` stands for a loop that has a tick after each poll.

Every finger is captured. One whose capture is lost, or that is down when the page is hidden, loses the focus or changes its size, is cancelled. The insets come from CSS, so the page needs `<meta name="viewport" content="width=device-width, initial-scale=1, viewport-fit=cover">`, and the canvas `touch-action: none`. They are also in `HostFacts.safe_insets`. `session.touches()` shows what the host has.

For games that assign controllers themselves, call `session.set_auto_seats(false)`. Polling still updates `session.pads()` and leaves keyboard and mouse input on seat zero.
