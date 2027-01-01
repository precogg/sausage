# Three-Ring Capability Isolation

- Ring 0 (sim/, core, world, time, geo, nav, nav_bake, jobs): caps: [], zero needs, zero FFI. Millisecond tests + @budget(max_heap_allocs: 0).
- Ring 1 (game/, platform, ui, anim, render, observe, scene, etc.): algebraic services only, zero allow_ffi.
- Ring 2 (app/, jolt, sdl3, audio, net, steam, voice_native, openxr, android_host): only layer permitted FFI. Batched @repr(C) shims.
- Threads: what `sausage dev` reloads may start none, as the code under one would go away. So each package of the game that [targets] names, but for ship, and each that those depend on says caps: [] in its package.blood, and `sausage check` refuses one that does not (check.reload_caps). app/ and your tools may have threads.
- Dev/Editor isolation: dev/ and editor/ targets never link into production app/, nor do the engine's host, guest, runner, deck, edit, netlab, net_dev, content_dev, voice_dev and xr_dev.
