# A Game's Folders

How these go together in a running game: `sausage guide spine`.

- sim/    Ring 0: the rules, and the facts they tell. No devices.
- game/   Ring 1: the state, on_reload, tick (60 per second) and draw. `sausage dev` reloads it with sim/.
- app/    Ring 2: the program that ships. `--smoke N` plays N ticks without a window, prints a JSON report and saves smoke.png.
- assets/ Pictures, meshes, shaders, sounds and effects, read by name in on_reload. See `sausage guide assets`.
- dev/    Your own tools, for `sausage x`. They never ship. See `sausage guide commands`.
- tests/  Plays the game with no screen.
- sausage.toml  `[engine]` has version = "0.0.1" for an installed release, which then runs every command here, or path = "../sausage" for a checkout.
                 Commands work in any folder of the project, and paths that you type count from there.
                 To change the engine, end `sausage dev` first: nothing else may bring another one while it runs (sync.dev_running).
- workspace.blood  The packages of the game, and `toolchain`: the version of Blood that builds it, whichever is installed. It has to be the engine's: `sausage sync` says when the engine has gone on to another, and what to run then.
- .sausage/  Staged by `sausage sync`: the engine packages that your package.blood files name, and what those need. Never edit it. sausage.lock lists what is in it.

sausage.toml:
  [project] name     Names the program
            version  As 1.0.0; needed once the game has packs or mods
  [content] ...      Which assets ship together; see `sausage guide packs`
  [text]    base     The language that the others in assets/locales/ are checked against (en). `sausage check` refuses a missing or unknown key, a placeholder that differs, and broken markup
  [engine]  path     The engine's folder. --engine and SAUSAGE_HOME win over it
  [targets.NAME] package = "other_app"   An extra native entry point for `sausage build --target NAME`. Use -o build/NAME to keep the outputs side by side.
  [targets] ship     The package with main (app)
            game     The package to reload (game)
            state    The state type (<game>.GameState)
            seat     Optional: a function that says which pad is which player; see `sausage guide spine`
            show     Optional: a type for effects, sounds and other things that are only seen, heard and felt; see `sausage guide hotreload`
            frame    Optional: a function that works for the picture after the ticks, such as loading; see `sausage guide assets`
            rules    Optional: the packages with the rules, by name or folder, when they are not in sim/, as ["cards"]. `sausage check` keeps the clock and threads out of them; [] says that the game has none
  [dev.perf] channels = ["frame", "sim", "32=ai"]   What `sausage dev` measures; all of the engine's without it
  [dev.dvr] seconds = 30, keyframe = 60   How much of the past it keeps, and the ticks between two checkpoints of it
  [dev.panels] text = "compact"   How large its panels write: normal, compact, or pixels to a letter such as 16
  [dev.deck] ask = "top"   Has the row of `sausage ask` along the upper edge of the window, not over the bar below
  [dev.commands] levels = "dev/levels"   What `sausage x levels` builds and runs
  [shaders] formats = ["spirv", "msl", "wgsl"]   The defaults for cooking. Add "dxil" for Direct3D 12 with DXC installed. A target using gpu_bgpu ships WGSL. SDL ships native formats for the host unless you list the native formats to keep. Optional packs retain all cooked formats. See ADRs 0069, 0110 and 0114.

On SDL the default driver is Vulkan. SAUSAGE_GPU_DRIVER=direct3d12 or metal asks for another, where the shaders have its code; without Vulkan one of those is taken by itself. The engine's own shaders get it from bun tools/build_shaders.ts --formats spirv,msl,dxil. A game's shaders need the code of each driver the engine may open there: Vulkan, and Direct3D 12 on Windows or Metal on macOS where the engine's shaders have it, or the one SAUSAGE_GPU_DRIVER names. build, run, dev and test refuse it otherwise (shader.formats_differ).

For sdl-jolt in an engine checkout, build the native libraries once with bun tools/build_deps.ts. The blood preset needs no archives. See `sausage guide ship` for browser targets.
`sausage check` and `sausage build` refuse (check.ship_imports_dev) when the ship package reaches host, guest, runner, netlab, net_dev, .sausage/dev, dev/ or a package of [dev.commands]. `sausage check` also refuses (check.reload_caps) a package that `sausage dev` reloads without the line caps: []; see `sausage guide rings`. And it refuses (check.rules_clock, check.rules_effort) std.perf, std.sync and effort in sim/, in what [targets] rules names and in the game's own packages that these use, but in files ending in _tests.blood: with a clock or a thread the same input gives another result on another machine and in a replay.
