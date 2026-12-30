# The Program That Ships

## Browser builds

  sausage new orchard --preset blood --web
  cd orchard
  sausage doctor
  sausage check --target web
  sausage build --web
  sausage run --web

Install wasm-ld from LLD 18 or newer. On Debian or Ubuntu with LLVM 18 packages, install lld-18 and set `export BLOOD_WASM_LD=/usr/bin/wasm-ld-18`. On macOS use `brew install lld` and put its bin directory on PATH. On Windows set BLOOD_WASM_LD to the full path of wasm-ld.exe from LLVM. Run `sausage doctor` in the game to check the selected executable.

With either desktop preset, --web adds [targets.web] for web_app on wasm32. The browser uses web_host, gpu_bgpu, box3d and audio_baudio with audio_baudio_web. Add net_web for multiplayer (see `sausage guide online`). The [targets.web.dev] substitutions let `sausage dev --target web` reload the same game natively with window_bgpu and audio_baudio_native. Test browser APIs in a WebGPU browser with `sausage run --web`, which serves the build on loopback.

Publish the whole build/web/ directory over HTTPS. Keep index.html, sausage.js, game.wasm, game.json, packs/ and licenses/ together and serve WASM as application/wasm.

## Desktop builds

Both presets support --smoke. After the requested frames, the test completes a round, saves options and a record in memory, restarts from them and selects Quit. Look for restarted and ok in its JSON. The second-copy warning below applies to sdl-jolt.

  sausage build --release          build/NAME and its assets in build/NAME.packs/; -o PATH puts it elsewhere
  sausage build --release --single-file   The same, with the assets packed into one binary
  build/NAME --smoke 200           200 ticks without a window: a line of JSON, and the last frame in smoke.png. Exit code 1 if something is wrong
  build/NAME --save-dir FOLDER     The player's files there, and not in their own folder
  build/NAME --allow-second-copy   No warning when the game runs twice on this machine
  build/NAME --no-mods             Without the mods of the player; `sausage guide mods`
  sausage run --release -- --smoke 200    Both at once

- On x86-64 it needs a processor with AVX2 (x86-64-v3: Intel from 2013, AMD from 2015). BLOOD_CPU does not change that for `sausage build` and `run`.
- Before others play it, change ORG and ID in app/src/main.blood: they name the folder with the player's files, so they stay as they are after that.
- Two copies of a game share its saves, and the last to save wins. So a second one tells its player that, in a small window, and goes on after OK. sdl3.SaveDisk.open does it, after the Session is open; the words for another language are its sdl3.SecondCopy { words }. platform.SaveStore.second_copy() tells the game. A copy with a --save-dir of its own shares no saves and is not warned. `sausage dev` opens no saves, so start as many as you like.
- `sausage run -- --allow-second-copy` hands it on. An argument of your own goes into `run` in app/src/main.blood: sdl3.StartArgs.read takes out the three above and leaves the rest.
- `smoke` in app/src/main.blood says who presses what in those ticks. Change it with the rules, and look at `ok`, `problems`, `round` and render.skipped_meshes.
- What a player never needs stays out: leave_out under [assets] in sausage.toml, `sausage guide assets`.
- Hand out `licenses/` beside the program with it: the notices of what the game links. Yours go into licenses/ of the game's folder. `sausage guide licenses`.
- `sausage check` says when something for development would ship. dev/ and tests/ never do.
- smoke needs a graphics driver for Vulkan, and Mesa's software one will do. `sausage doctor` says which there is, or what to install.
