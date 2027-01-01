# The Program That Ships

## Browser builds

  sausage new orchard --web
  cd orchard
  sausage doctor
  sausage check --target web
  sausage build --web
  sausage run --web

Install wasm-ld from LLD 18 or newer. On Debian or Ubuntu with LLVM 18 packages, install lld-18 and set `export BLOOD_WASM_LD=/usr/bin/wasm-ld-18`. On macOS use `brew install lld` and put its bin directory on PATH. On Windows set BLOOD_WASM_LD to the full path of wasm-ld.exe from LLVM. Run `sausage doctor` in the game to check the selected executable.

With either desktop preset, --web adds [targets.web] for web_app on wasm32. The browser uses web_host, gpu_bgpu, box3d and audio_baudio with audio_baudio_web. Add net_web for multiplayer (see `sausage guide online`). The [targets.web.dev] substitutions let `sausage dev --target web` reload the same game natively with window_bgpu and audio_baudio_native. Test browser APIs in a WebGPU browser with `sausage run --web`, which serves the build on loopback. A phone plays it with fingers: with a cable, `adb reverse tcp:PORT tcp:PORT` and http://localhost:PORT/ in Chrome, as WebGPU needs localhost or HTTPS. If you write an index.html of your own, keep `viewport-fit=cover` and `touch-action: none` from the one that the build makes.

Publish the whole build/web/ directory over HTTPS. Keep index.html, sausage.js, game.wasm, game.json, packs/ and licenses/ together and serve WASM as application/wasm.

## Android builds

sausage new orchard --android makes a game with an app for phones in android_app/ and [targets.phone], beside the desktop and, with --web, the browser. For a game that is there already, write the target and the package:

  [targets.quest]
  package = "quest_app"
  platform = "android"

  [targets.quest.android]
  id = "com.example.game"    the app's name for the system. It never changes again
  version_code = 1           a whole number that grows with each upload
  min_sdk = 32               the default
  target_sdk = 34            the default, which Meta's store asks for. Google Play asks for 36 on phones
  icon = "art/icon.png"      a PNG of 192x192. A release needs it
  orientation = "any"        the default; or "landscape" or "portrait", each either way round

  sausage doctor                          looks for the SDK, NDK, JDK and the headset
  sausage build --target quest            build/quest/NAME.apk, which can be debugged
  sausage build --target quest --release  the same for players. It needs [project] version too
  sausage build --target quest --release --over OLD.apk    fails unless it installs over the one that players have
  sausage run --target quest              installs it with adb, starts it and shows its log until Ctrl+C
  sausage crash                           the newest crash of the app on the connected device, with names and lines

It needs no Gradle. Set ANDROID_HOME to an SDK with the NDK, build tools 35 or later and the platform of target_sdk, and have a JDK on PATH.

quest_app/ depends on android_host and gpu_bgpu, and exports the game's start: @export("sausage_android_main") pub fn start(). android_host calls it on a thread of its own, and the activity ends when it returns. There, open android_host.Session, wait for first_window(), open gpu_bgpu.Session.native on it, and call host.pump(mut gpu) before each frame. It answers .Frame, .Suspended or .Quit:

- .Suspended comes once when the player leaves. Save then, and have it on the disk before the next pump, which sleeps until the game goes on: Android may end it in its sleep without a word. A thread writes the saves, so wait for it: saves.drain(200u32, { => desktop_io.sleep_ns(5_000_000) }) if the game has a save.SaveManager, and then disk.flush(1500) for everything else. Together that is 2.5 seconds at most, and Android waits for 3. flush gives .Ok or .Idle when all is on the disk, .Err with the reason when something is not, and .Pending when the time was up.
- The window goes and comes while the game runs. pump takes care of it, and textures stay. Without one, platform.Gpu.begin_screen() has ready at 0.
- host.seconds() stands still while the game sleeps.
- What goes to stderr is in Android's log. host.stats() is the state of it all as text() and json().
- Gamepads: provide android_host.Input(host.handle) for platform.Input, whose poll has them in their seats. A game that seats its pads itself calls host.set_auto_seats(false), and host.poll_raw_pads(mut pads) after each pump.
- Fingers: after platform.Input.take_touches(true) they are in InputFrame.touch, as in a browser (`sausage guide input`). In a loop that does not tick once for each poll, take input = input.followed_by(host.poll_after(input, ticked)) after each pump, and input = input.after_tick() after each tick. ticked says whether a tick ran since the last poll.
- Back of the system is platform.UI_CANCEL | platform.UI_BACK in seat 0 for one press, and does not leave the game by itself. Go a page back, and from the first page end the loop or call host.quit(). Keys of a keyboard and mice go back to the system for now.
- The bars are hidden, and the picture goes under the camera. Keep clear of InputFrame.touch.safe, or of facts().safe_insets on a device without a touch screen. When the device is turned, view_w, view_h and the insets change, and the game goes on.
- Sound: audio_baudio with audio_baudio_native, as on a desktop. Call host.use_sound() once, which asks Android for the sound while the game runs, and output.set_active(host.may_sound()) after each pump, also for .Suspended. When headphones come or go, the output goes on by itself.
- Provide android_host.Host(host.handle) for platform.Host: facts().android is true, and form_factor is .Headset, .Handheld or .LivingRoom.

Files:

- let files = host.open_packs()? has the packs of the APK, read where they are in it. It needs std.os.Libc, which start provides beside std.sys.Host. files.handle goes to assets.Live. For desktop_io.Loader, which reads in the background, call assets.Library.open_slices(assets.own_build(), host.packs()?). The APK has all packs, and no others come later: there are no mods, and no optional packs from a store.
- let folders = host.folders()? is the app's own folder. let disk = desktop_io.SaveDisk.open(folders)? opens it, which needs std.sys.Threads.Live. Then provide desktop_io.SaveStore(disk) and desktop_io.OptionFile(disk), as on a desktop, and disk.close() at the end. desktop_io.find_storage is for desktops.
- Uninstalling the app or clearing its data takes the saves with it.

examples/sandbox_android in the engine is such an app, and examples/sandbox_touch is one for fingers. net, steam, voice, sdl3 and jolt are refused on Android (ADR 0120).

Keys:

- Without a key, a build without --release is signed with this machine's debug key, which no store takes. A release refuses that (android.no_key, android.debug_key).
- For a release set SAUSAGE_ANDROID_KEYSTORE to the file, SAUSAGE_ANDROID_KEY_ALIAS, SAUSAGE_ANDROID_KEYSTORE_PASSWORD, and SAUSAGE_ANDROID_KEY_PASSWORD if the key has one of its own. The passwords are only read from there: never write them into sausage.toml or into a command, and keep the key out of the repository.
- Keep the key, and a copy of it: an app takes updates only with the same one, and only with a higher version_code. --over names the APK that players have, and fails with android.other_key, android.version_not_raised or android.other_app.

Crashes:

- The library in the APK is stripped. Its symbols are beside the APK, as NAME.symbols/libgame.so, and a build id says which belong together. The next build replaces them, so keep the folder of each release that you hand out, and do not publish it.
- sausage crash asks the connected device. sausage crash LOG reads a file with what `adb logcat -d -b crash` says, or a tombstone, and - reads standard input. --symbols FOLDER names the symbols of an older APK. Those of another build are refused (android.other_symbols), as their names would be wrong.
- When Blood stops a fault, such as an index out of range, the stack is gone before Android sees it. The line above the trace then has the function and its line, and the trace itself only the host.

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
