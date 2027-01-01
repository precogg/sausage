# ADR 0114: Composable Backend Ingredients, Pure-Blood Default Preset, and Browser Targets

- **Date:** 2026-12-28
- **Status:** Accepted
- **Accepted:** 2026-12-28, by the user
- **Builds on:** [ADR 0001](0001-three-ring-workspace-and-dependencies.md), [ADR 0035](0035-wgsl-shaders.md), [ADR 0051](0051-pipeline-preparation.md), [ADR 0062](0062-netlab-chaos-and-multi-peer-harness.md), [ADR 0068](0068-steamworks-shim.md), [ADR 0069](0069-shaders-for-direct3d-12-and-metal.md), [ADR 0074](0074-core-and-optional-modules.md), [ADR 0079](0079-netcode.md), [ADR 0083](0083-the-spine-of-a-game.md), [ADR 0089](0089-content-packs-vfs-and-streaming.md), [ADR 0104](0104-releases-versioning-and-installation.md), [ADR 0110](0110-metal-shaders-by-default.md)
- **Amends:**
  - [ADR 0001](0001-three-ring-workspace-and-dependencies.md) and `AGENTS.md`: adds Ring 1 (`desktop_io`, `box3d_api`, `box3d`, `audio_baudio`), Ring 2 (`window_bgpu`, `gpu_bgpu`, `audio_baudio_native`, `audio_baudio_web`, `web_host`, `net_web`), and Ring 2 dev-only (`runner_core`, `box3d_dev`) packages; documents audited FFI/unsafe in `third_party/`; allows multiple production entry packages
  - [ADR 0051](0051-pipeline-preparation.md): defines non-blocking browser pipeline validation (`Pending` until async completion; `wait: true` cannot block on `wasm32`)
  - [ADR 0069](0069-shaders-for-direct3d-12-and-metal.md) and [ADR 0110](0110-metal-shaders-by-default.md): adds `wgsl` to `cook.Formats` and default cooked formats, adds cooked `discards` metadata (`SGS3`), and strips shaders per target's GPU ingredient
  - [ADR 0074](0074-core-and-optional-modules.md): updates the package taxonomy, generalizes Rule D's `.sausage/dev/host` from additive modules to pluggable core backends via `runner_core`, and reaffirms Rule E (honest interfaces over leaky universal abstractions)
  - [ADR 0083](0083-the-spine-of-a-game.md): allows preset-specific host entry templates sharing one gameplay spine
  - [ADR 0104](0104-releases-versioning-and-installation.md): includes `third_party/` vendored Blood sources and pre-bundled browser runtime/rendezvous assets in engine releases

## Open questions (all answered on 2026-12-28)

1. **Name for the C/C++ native preset (`sdl3` `SDL_GPU` + `jolt` + `audio`)?** *Answered on 2026-12-28:* **`sdl-jolt`**. Once proven (Slice 9), the pure-Blood preset (`blood`: `desktop_io` + `window_bgpu` + `gpu_bgpu` + `box3d` + `audio_baudio` + `audio_baudio_native` on desktop—zero C/C++ archives in shipped single-player games—and `web_host` + `gpu_bgpu` + `box3d` + `audio_baudio` + `audio_baudio_web` + `net_web` in the browser) becomes the default for `sausage new`. Games needing full desktop gamepads/haptics/IME today swap in optional `sdl3` (window-only); games targeting consoles or tuned for Jolt active ragdolls (such as `games/ragball` and `packages/human`) use `sdl-jolt` or custom wiring.
2. **Step-driven frame loop instead of JSPI?** *Answered on 2026-12-28:* **yes** (`sausage_start`, `sausage_frame`, `sausage_tick`, `sausage_stop` instead of JSPI).
3. **Browser play over WebRTC first, WebTransport later?** *Answered on 2026-12-28:* **yes** (WebRTC first; WebTransport stays `undecided` until a game wants dedicated servers).
4. **Who runs the rendezvous and relay servers?** *Answered on 2026-12-28:* **yes**—Sausage ships `tools/rendezvous.ts` for each game to self-host and issue short-lived TURN credentials from an operator-supplied secret (Sausage hosts neither), **plus a Cloudflare-oriented scaling guide** (Cloudflare Realtime/Calls TURN for global anycast relay and Cloudflare Workers / Durable Objects for scaled signaling, delivered in Slice 8's guide text).
5. **Gate browser-only work after Slice 5, and the default-preset flip after Slice 8?** *Answered on 2026-12-28:* **yes** (browser-only Slices 6–7 proceed only after Slice 5 passes real-GPU proofs in Chrome plus at least one of Firefox or Safari; flipping `sausage new`'s default preset in Slice 9 requires explicit user sign-off after Slice 8; `packages/human` and `packages/human_nav` remain `jolt`-backed until a `box3d` rig variant is built).

## Context

Sausage currently ships desktop games through `SDL_GPU` ([gpu.c](../../packages/sdl3/csrc/gpu.c)), C++ `JoltPhysics` ([packages/jolt](../../packages/jolt/package.blood)), `SDL_AudioStream` + `stb_vorbis` ([packages/audio](../../packages/audio/package.blood)), and ENet ([packages/net](../../packages/net/package.blood)). None reaches `wasm32-unknown-unknown` directly:

- **`SDL_GPU`:** we vendor SDL 3.4.23 (Vulkan, Direct3D 12, Metal). An [experimental WebGPU backend](https://github.com/libsdl-org/SDL/pull/16020) merged on 2026-11-28 lists busy waiting, a leak, and missing thread safety, and [requires Asyncify](https://github.com/libsdl-org/SDL/pull/16853).
- **Jolt and our C shims** require libc, absent on Blood's `wasm32-unknown-unknown` target.
- **ENet** requires UDP sockets, unavailable in browsers.

Three pure-Blood libraries now cover graphics, physics, and audio across **both native desktops and browsers**:

- **[bgpu](https://github.com/Joseluk/bgpu)** (pinned baseline `v0.1.4`, `b8861d3`): a Blood port of `wgpu` supporting Vulkan, Direct3D 12, Metal, and OpenGL on desktop plus WebGPU in browsers, alongside `bgpu-window` (minimal Win32/X11/Wayland/AppKit windows returning `bgpu_core.WindowHandle`—currently layout-dependent keys, merged Shift, no focus-loss/text events, and no gamepads/haptics/cursor-lock/fullscreen/IME).
- **[bbox3d](https://github.com/Joseluk/bbox3d)** (pinned baseline `v0.2.3`, `324e58d`): a pure-Blood 3D physics engine (zero FFI, bit-exact native ↔ WebAssembly) with spheres, capsules, convex hulls (up to 128 vertices/faces/edges), triangle meshes, terrain, compounds, CCD, 13 joint kinds, sensors, casts, and snapshots. Declares `caps: [.Scheduler]`.
- **[baudio](https://github.com/Joseluk/baudio)** (pinned baseline `f153bb3`): a pure-Blood audio mixer with zero host capabilities in its core (voices, nested buses with volume/fade/pause, linear resampling, spatial audio, streaming, WAV/Ogg Vorbis/FLAC/MP3 decoders), native OS device adapters (WASAPI, ALSA/PulseAudio, Core Audio), and a browser AudioWorklet bridge.

### Verified codebase constraints

1. **`packages/sdl3` couples windowing, `SDL_GPU`, and desktop host utilities.** [session.blood](../../packages/sdl3/src/session.blood) and [sdl3_shim.c](../../packages/sdl3/csrc/sdl3_shim.c) couple `SDL_Window` to `SDL_GPUDevice`, and [window.c](../../packages/sdl3/csrc/window.c) routes `present_mode` straight into `w->gpu`. Furthermore, the game template ([main.blood](../../packages/cli/templates/game/app/src/main.blood)) depends on `sdl3` for `StartArgs`, `find_storage`, second-copy locking, `SaveStore`, `OptionFile`, `AssetLoader`, `tell_player`, clocks, and headless smoke capture.
2. **`packages/gpu` and `packages/cook` assume SPIR-V is always present.** [shader.blood](../../packages/cook/src/shader.blood) emits `SGS1` whenever one code remains and unconditionally keeps SPIR-V; [device.blood](../../packages/gpu/src/device.blood) reads every `SGS1` as SPIR-V, rejects `SGS2` without `.Spirv`, scans SPIR-V opcodes in `shader_discards()`, and infers `ShaderFormat` solely from `GpuDriver`. [assets.blood](../../packages/cli/src/assets.blood) strips formats by host OS globally across the workspace rather than per target. `platform.GpuCaps` also crosses the hot-reload guest ABI ([sausage_api.h](../../packages/guest/csrc/sausage_api.h)).
3. **`packages/runner` statically links `sdl3`, `jolt`, and `audio`, and `sausage sync`/`modules` are workspace-wide.** [packages/runner/package.blood](../../packages/runner/package.blood), [exports.blood](../../packages/runner_core/src/exports.blood), [window_exports.blood](../../packages/runner_core/src/window_exports.blood), [seats.blood](../../packages/runner_core/src/seats.blood), and [outside.blood](../../packages/runner_core/src/outside.blood) directly depend on concrete backends (including light/whole physics snapshots, sound source keys, replay fingerprints, and SDL virtual pads). [closure.blood](../../packages/cli/src/closure.blood) and [modules.blood](../../packages/cli/src/modules.blood) compute one workspace-wide union rather than per-target providers.
4. **Blood 0.0.25 capabilities, `std.Unsafe`, `wasm-ld`, and vendoring boundaries.** Blood 0.0.25 enforces `caps: []` transitively (so a reloadable `game` with `caps: []` cannot depend directly on `bbox3d`'s `caps: [.Scheduler]`), permits `allow_ffi: true` (plus `allow_callbacks`) on fetched `.Git` dependencies while restricting **`std.Unsafe`** to local workspace members (`bgpu`, `bgpu-window`, and `baudio`'s WASAPI/Core Audio adapters use `std.Unsafe`), and requires a system `wasm-ld` on `PATH` for `wasm32` links. Meanwhile [sync.blood](../../packages/cli/src/sync.blood) only enumerates `packages/*` and skips `vendor/`, [package.ts](../../tools/lib/package.ts) only packs `packages/` and `shaders/`, [release.ts](../../tools/release.ts) enforces engine `VERSION` on all `packages/*`, and [licenses.blood](../../packages/cli/src/licenses.blood) expects licenses beside fetched `package.blood` (whereas upstream repos keep `LICENSE` at repo root).
5. **`packages/assets`, `packages/netcode`, and `packages/netlab` assume native OS/sync APIs.** [library.blood](../../packages/assets/src/library.blood) and [shipped.blood](../../packages/assets/src/shipped.blood) require `std.sys.Fs` and `std.sys.Process`; [netcode/src/host.blood](../../packages/netcode/src/host.blood) requires `std.sys.Random`; [netlab/src/contract.blood](../../packages/netlab/src/contract.blood) polls both peers synchronously in a blocking loop incompatible with JS run-to-completion.

### What other engines do

- **Godot 4** initially required web threads (and cross-origin isolation headers that authors often [cannot set on game portals](https://godotengine.org/article/progress-report-web-export-in-4-3/)); since 4.3, single-threaded web builds are [the preferred default](https://docs.godotengine.org/en/stable/tutorials/export/exporting_for_web.html). We adopt: no WASM threads on web (auxiliary Web Workers are used only for AudioWorklet PCM output and background host tick timers, neither requiring `SharedArrayBuffer` or COOP/COEP headers).
- **Unity** [documents](https://docs.unity3d.com/Manual/WebGPU-limitations.html) uneven WebGPU device/format support and users report [iOS Safari memory reloads](https://discussions.unity.com/t/webgl-memory-increment-issue-and-crash-on-ios/894771). We adopt: hard size/memory budgets and no promise for phones.
- **Bevy** [kept WebGL2 as default](https://bevy.org/news/bevy-webgpu/) for reach. We reject WebGL2 to avoid a third shader dialect and second renderer limit set.
- **Thin evidence:** the Unity threads are anecdotes and the Bevy post is from 2023.

### Evidence

Tried on 2026-12-28 on Linux with Blood 0.0.25, `bgpu` 0.1.4 (`b8861d3`), and `bbox3d` 0.2.3 (`324e58d`). Trial code is not in the repository; Slices 1–5 replace it with permanent tests.

| Question | Result |
|---|---|
| Does our renderer compile to WebAssembly? | Yes, unchanged (`render`, `gpu`, `platform`, `core` over `gpu.Probe` ran 3 frames in Node, zero host imports). 1.8 MB raw, 0.5 MB gzipped |
| Does `bbox3d`? | Yes, zero host imports. 1.1 MB raw, 0.4 MB gzipped |
| Same result as native? | 512 boxes for 300 steps: height of the last box has the same 32 bits (no other values compared yet) |
| How much slower? | 66–69 ms in Node vs. 17–19 ms native (~3.7x) |
| Does `bgpu` draw without JSPI? | Offscreen texture only: with `WebAssembly.Suspending`/`promising` deleted, 120 triangle frames drew exact pixels. Adapter/device awaited before start |
| How large is `bgpu`? | Triangle is 4.2 MB raw, 1.5 MB gzipped (includes shader validation) |

**Not shown by this:** visible canvas presentation, resize, and teardown without JSPI (upstream `bgpu-hal/web/surface.blood`, `surface/configure.blood`, and `device/device.blood` currently reach suspending JS imports—addressed in Section 2 & Slice 5), real GPUs, Firefox, Safari, native windowed `gpu_bgpu`, `baudio` device output, or combined audio+netcode WASM size.

## Decision

### 1. Composable ingredients, distinct package names, and presets

Browser support is **not** a separate walled-off stack. Every backend is an independent **ingredient** running on every platform it can support; **presets** only scaffold a sensible set of ingredients into `package.blood` (ADR 0074 Rule C). Each package belongs to **one ring** and has a name distinct from upstream packages and game targets:

| Domain / Service(s) | Engine Package | Runs on | Ring | Tier | Dev / Reload |
|---|---|---|---|---|---|
| Host-neutral desktop utilities (`StartArgs`, storage dirs, locks, pure-Blood `SaveStore`/`OptionStore`/`AssetLoader`, clocks) | **`desktop_io`** | Native | 1 (`std.sys.*`) | Optional | Steady dev host |
| Window, Input, Host (zero-C desktop) | **`window_bgpu`** (over `bgpu-window`) | Native | 2 | Optional | Steady dev host |
| Window, Input, Haptics, Host, Storage, Loader (full desktop) | `sdl3` (full or window-only) | Native *(future: `emsdk`)* | 2 | Optional | Steady dev host |
| Browser host (`Window`, `Input`, `Host`, `Assets`, `AssetLoader`, `SaveStore`, `OptionStore`, `Random`) | **`web_host`** | `wasm32-unknown-unknown` | 2 | Optional | Browser build only (dev via explicit substitution) |
| `Gpu` | **`gpu_bgpu`** (over `bgpu`, window-agnostic) | Native **and** `wasm32-unknown-unknown` | 2 | Optional | Steady dev host |
| `Gpu` | `sdl3` (`SDL_GPU`) | Native *(future: `emsdk`)* | 2 | Optional | Steady dev host |
| Direct `box3d` service & typed structs (`caps: []`, zero `bbox3d` dep) | **`box3d_api`** | Native, `wasm32-unknown-unknown`, `emsdk` | 1 (`caps: []`) | Optional | Safe in reloadable `game/` |
| Physics provider (`box3d_api` + `platform.Physics` over `bbox3d`) | **`box3d`** | Native, `wasm32-unknown-unknown`, `emsdk` | 1 (zero FFI) | Optional | Steady dev host (+ `box3d_dev` for direct API) |
| Physics (`jolt` + `platform.Physics`) | `jolt` | Native *(future: `emsdk`)* | 2 | Optional | Steady dev host |
| Audio mixer + Ring 1 bus DSP (`platform.Audio` + direct API) | **`audio_baudio`** (over `baudio`) | Native, offline, `wasm32-unknown-unknown` | 1 (zero FFI) | Optional | Steady dev host (offline or with sink) |
| Audio native OS device thread/sink | **`audio_baudio_native`** | Native | 2 | Optional | Steady dev host |
| Audio browser Worklet sink | **`audio_baudio_web`** | `wasm32-unknown-unknown` | 2 | Optional | Browser build only |
| Audio (`SDL_AudioStream` + `stb_vorbis`) | `audio` | Native *(future: `emsdk`)* | 2 | Optional | Steady dev host |
| `Net`, `Sockets`, `Online` | `net`, `steam` | Native | 2 | Optional | Rule D (`net_dev`) |
| `Net`, `Sockets`, `Online` | **`net_web`** (WebRTC + rendezvous) | `wasm32-unknown-unknown` | 2 | Optional | Browser build / multi-tab tests |
| Backend-agnostic dev runner & direct `box3d` Rule D bridge | **`runner_core`**, **`box3d_dev`** | Native | 2 | Dev only | Never ships (`dev_in_ship`) |

#### Honest interfaces (reaffirming ADR 0074 Rule E)

Switching stacks does not need to be automatic behind a leaky lowest-common-denominator wall where games get stuck:

- **Shared Ring 1 services where contracts fit** (`platform.Gpu`, `platform.Audio`, `platform.Net`/`Sockets`/`Online`, `platform.Window`/`Input`/`Host`, and the documented supported subset of `platform.Physics` for cross-cutting kits like `camera` and `scene_physics`), with loud `core.Diagnostic` refusals or cook/check-time errors for unsupported features—never silent no-ops.
- **Direct typed APIs per backend** (such as `box3d_api` vs. `jolt`), so games targeting multiple stacks use separate target packages (e.g. `app/` and `web_app/`) and compile-time/module replacements wherever solver or platform behavior diverges.

#### Presets and the pure-Blood default

- **Pure-Blood preset (`blood`, target default once Slice 9 passes):**
  - Desktop (`app/`): `desktop_io` + `window_bgpu` + `gpu_bgpu` + `box3d` + `audio_baudio` + `audio_baudio_native` — **zero C/C++ archives and zero C code in shipped single-player desktop games** (no `build_deps.ts` required; opting into desktop multiplayer via `net` adds ENet's C archive until a pure-Blood desktop transport exists). Games needing desktop gamepads, haptics, IME, or 3D cursor lock today swap `window_bgpu` → optional `sdl3` (window-only) until a standalone pure-Blood desktop window+gamepad library exists.
  - Browser (`web_app/`): `web_host` (including the Web Gamepad API and Pointer Lock) + `gpu_bgpu` + `box3d` + `audio_baudio` + `audio_baudio_web` + `net_web`.
- **C/C++ native preset (`sdl-jolt`; stays default until Slice 9, opt-in thereafter):**
  - Desktop (`app/`): `sdl3` (`SDL_GPU` + window/gamepads/haptics) + `jolt` + `audio` + `net` (+ optional `steam` / `voice_native`), for consoles and Jolt-tuned active-ragdoll games (`games/ragball`, `packages/human`).
- **Custom combinations:** any target-compatible mix wired in `package.blood` works directly (e.g. `sdl3` window-only + `gpu_bgpu` + `box3d` + `audio_baudio_native`).

#### Multi-target `sausage.toml`, per-target resolution, and `third_party/` vendoring

- **Manifest:** `[targets] ship = "app"` stays backwards-compatible. Additional targets use named tables under `[targets.<name>]` (refusing reserved `[targets]` keys such as `game`, `state`, `show`, `editor`, `rules` with a diagnostic):

  ```toml
  [targets]
  ship = "app"

  [targets.web]
  package = "web_app"
  platform = "wasm32"   # native | wasm32 | future: wasm32-emscripten

  # Explicit native dev wiring for non-native targets (optional; omitting refuses `sausage dev --target web`):
  [targets.web.dev]
  window = "window_bgpu"          # or "sdl3"
  audio = "audio_baudio_native"   # or "audio"
  # Optional reload-root overrides (state/show/seat/frame inherit the overridden `game` package unless named):
  # game = "game_web"
  ```

- **Per-target checks & builds:** `sausage sync` stages the workspace union, while `sausage check`, `sausage build --target <name>` (`--web` shorthand for `--target web`), `sausage run --target <name>`, `sausage loop run --target <name>` ([replay.blood](../../packages/cli/src/replay.blood)), archive checks, license checks, dev-in-ship checks, and backend selection for `sausage dev --target <name>` resolve **strictly from the selected target's reachable dependency graph** (never from workspace-wide `sausage.lock`). Incompatible packages fail with `check.target_incompatible`. When a target reaches both `sdl3` and `gpu_bgpu`, `gpu_bgpu` selects `sdl3` in window-only mode. For non-native targets (`wasm32`), `sausage dev --target <name>` applies the explicit `[targets.<name>.dev]` substitutions (preserving the target's cross-platform ingredients like `box3d` and `gpu_bgpu`), or refuses cleanly with a diagnostic when no native substitution is declared. `sausage doctor` and `wasm32` builds check for `wasm-ld` on `PATH` and emit an actionable diagnostic when missing.
- **Vendoring under `third_party/` & licenses:**
  - Pure-Blood `bbox3d` pins in `package.lock` (tag, commit, hash).
  - Packages whose transitive tree needs `std.Unsafe` or local patches (`bgpu` + `bgpu-window`, and the `baudio` source tree kept intact as one workspace namespace) live under root **`third_party/`**, governed by `third_party/manifest.toml` recording upstream URL, tag, commit, **ordered patch list, `upstream_hash`, and `patched_hash`**, member paths, and required notice files—avoiding `vendor/` (native archives) and `packages/` (engine `VERSION` checks). Both hashes are verified by `sync` / `release.ts`.
  - `sausage sync` and `closure.blood` resolve transitive dependencies across `packages/` and `third_party/`; `tools/lib/package.ts` includes `third_party/` (and pre-bundled web runtime + `rendezvous.ts`) in releases while excluding `third_party/` from `release.ts`'s engine-version check; `cook` and `gpu_bgpu` share one `bnaga` from `third_party/bgpu`.
  - Each wrapper package commits upstream `LICENSE` and `THIRD-PARTY-NOTICES.md` in its own `licenses/` directory; `licenses.blood` (updated in Slice 1) lets a wrapper's `licenses/` cover its pinned fetched or `third_party/` dependency and fails with `build.missing_license` if any `third_party/` source lacks a notice.

### 2. Step-driven browser loop, non-JSPI WebGPU, and async pipeline validation

Browser targets await all asynchronous initialization before entering WebAssembly (WebGPU adapter/device, WASM module, required pack closure, IndexedDB preload), then drive the game without JSPI:

```text
sausage_start() -> handle         once
sausage_frame(handle, now_ms)     from requestAnimationFrame (ticks + draws)
sausage_tick(handle, now_ms)      from hidden-tab worker timer (ticks only, no draw)
sausage_stop(handle)              on pagehide / teardown
```

- **Non-suspending WebGPU present, resize, and teardown:** `third_party/bgpu`'s web HAL is patched so `present`, surface reconfiguration (`configure` on resize), and device teardown (`destroy`/resource retirement) never call `Js.next_frame()` or wait on suspending JS imports. Instead, `web_host` acquires the canvas texture, runs `sausage_frame`, submits synchronously, defers resource destruction across frames, and returns cleanly to `requestAnimationFrame`.
- **Resumable async pipeline validation (amends ADR 0051):** On `wasm32`, `create_pipeline` does **not** immediately report `Made`. `gpu_bgpu` tracks generation-tagged WebGPU pipeline validation asynchronously so `pipeline_state(id, wait: false)` returns `Pending` until WebGPU resolves it to `Made` or `Refused` (letting `Device.look`, `AssetStore`, `QualityChange`, and surface/material reload preserve the previous working configuration on delayed rejection!). Calls with `wait: true` on `wasm32` cannot block; they return `Pending` (or `gpu.cannot_wait` for blocking-only paths like `finish_pipelines()`), and browser boot/quality switches poll `prepare_pipeline` / `prepare_quality` across frames until settled.
- **`Gpu.read_texture`** returns `0` with `gpu.cannot_wait` on `wasm32` (on native, `read_texture` remains fully supported for `fights.blood`, `runner/pictures.blood`, editor screenshots, and `--smoke`).
- **Late WebGPU errors & device loss:** Asynchronous WebGPU validation errors are drained per frame from a dedicated labeled error queue (never stuffed into destructive `Gpu.failure()`), surfaced in `web_host.Stats` and `Session.take_async_errors()`. WebGPU device loss is reported through `ScreenSize.failed` (which [renderer.blood](../../packages/render/src/renderer.blood) already handles).

### 3. Graphics, desktop windowing, and WGSL shaders

- **`packages/gpu_bgpu`** (Ring 2, Optional): implements `platform.Gpu` over `bgpu` on native desktop (Vulkan, Direct3D 12, Metal) and browser WebGPU, supporting **both** windowed surfaces (taking any `bgpu_core.WindowHandle` with zero dependency on `sdl3`, `window_bgpu`, or `web_host`) **and** headless offscreen rendering with native `read_texture`. Exposes `gpu_bgpu.Stats` as text/JSON. Slice 2a eliminates per-submit scratch `Vec` allocations in `third_party/bgpu`'s Vulkan queue and proves warmed `@budget(max_heap_allocs: 0)` submit+present end-to-end.
- **`packages/desktop_io`** (Ring 1, Optional, native): host-neutral desktop `StartArgs`, OS storage directory discovery, second-copy file locking, atomic pure-Blood `SaveStore`, `OptionStore`, and threaded `AssetLoader` over `std.sys.Fs` / `std.sync`, monotonic clock/sleep helpers, and OS error dialog fallback—shared by `window_bgpu` and usable without `sdl3`.
- **`packages/window_bgpu`** (Ring 2, Optional, native): wraps `bgpu-window` behind `platform.Window`, `platform.Input`, and `platform.Host` (plus headless mode for `--smoke`). Slice 2b patches `third_party/bgpu`'s `bgpu-window` with **physical USB HID scancodes**, separate left/right modifiers, **focus-loss events** (clearing held keys on Alt+Tab), basic text input events, function keys (`F1`–`F12` for the dev deck), and bounded `poll_after` accumulation. Desktop gamepads, haptics, IME, locked-relative mouse, and multi-display exclusive fullscreen return honest empty/refused diagnostics pointing to optional `sdl3` window-only (or a future standalone pure-Blood window+gamepad library).
- **Optional `sdl3` window-only seam:** adds `sdl3.Session.open_window_only(title, width, height, resizable)` (creating `SDL_Window` + input/pads/haptics/events without `SDL_GPUDevice`), a native handle accessor returning the exact handle `bgpu` expects (Win32 `HWND`/`HINSTANCE`, Xlib, Wayland, and macOS **`NSView`** from `NSWindow.contentView`—not `CAMetalLayer`), and decouples `present_mode`/resize from `w->gpu` in [window.c](../../packages/sdl3/csrc/window.c).
- **Shaders (`SGS3`), `GpuCaps` ABI, and per-target stripping:**
  - Add `ShaderFormat.Wgsl` and `GpuDriver.WebGpu` at the end of their enums, and add `shader_format: ShaderFormat` to `platform.GpuCaps`. Update [gpu.h](../../packages/sdl3/csrc/gpu.h), [gpu.c](../../packages/sdl3/csrc/gpu.c), layout size checks in [session_tests.blood](../../packages/sdl3/src/session_tests.blood), and **bump `SAUSAGE_API_VERSION`** in [sausage_api.h](../../packages/guest/csrc/sausage_api.h) so older guests are refused before binding.
  - Keep `SGS1` exclusively for lone legacy SPIR-V payloads. Introduce **`SGS3`** carrying the cooked `discards` bit and typed format table even when only a single `Wgsl` payload remains, while preserving full backward-compatible reading and SPIR-V discard scanning for existing `SGS1`/`SGS2` files. Update [shader_targets.blood](../../packages/cook/src/shader_targets.blood) cooking keys and [tools/build_shaders.ts](../../tools/build_shaders.ts).
  - Change `cook.Formats` to explicit flags `{ spirv, msl, dxil, wgsl }`. Include `wgsl` in `usual_formats()` (measuring the pack-size delta in Slice 2a) and regenerate [shaders_gen.blood](../../packages/render/src/shaders_gen.blood) with WGSL so default cooked packs and mods work on both `sdl3` and `gpu_bgpu` games.
  - `sausage build --target <name>` (minimal target selection in Slice 2a, full dev/check resolution in Slice 4) strips formats according to that target's GPU ingredient (`gpu_bgpu` → `wgsl` only; `sdl3` → OS formats), honoring explicit `[shaders] formats` and ADR 0110's optional-pack rule, and isolating/serializing per-target `shaders_gen.blood` / `own_build.blood` overlays.
- **Uniforms, formats, mipmaps, PNGs:** per-frame uniform ring buffer with 256-byte dynamic offsets; WebGPU MSAA 1 or 4 via `GpuCaps` (`render` uses `Rgba16Float`, core renderable in WebGPU; `Rg11b10Float` target refused when unsupported); backend-generated mipmaps; pure-Blood PNG decoder for `create_texture_from_png` (plus page preload on web).

### 4. Physics: `packages/box3d_api` (`caps: []`) + `packages/box3d` (Ring 1, native & web)

To let reloadable `caps: []` game libraries call `bbox3d`'s direct API without inheriting `bbox3d`'s `caps: [.Scheduler]`, physics follows ADR 0074 Rules A and E with a clean package split:

1. **`packages/box3d_api`** (Ring 1, `caps: []`, zero `bbox3d` dep): defines the direct `box3d` service, typed structs for all 13 joint kinds, soft-step tuning, wind/water/explosions, character movers, and `WorldView` inspection.
2. **`packages/box3d`** (Ring 1, zero FFI, wraps `bbox3d`): provides both `box3d_api` and the `platform.Physics` bridge (`box3d.Live`). Under `sausage dev`, **`packages/box3d_dev`** (Ring 2 dev-only Rule D adapter) exposes `box3d_api` across the reload bridge backed by the steady-host `box3d.World`, keeping game code `caps: []` and host DVR authoritative.

Honest mapping of [packages/platform/src/physics.blood](../../packages/platform/src/physics.blood) in `box3d.Live`:

| `platform.Physics` contract | In `packages/box3d` |
|---|---|
| `Box`, `Sphere`, `Capsule`, `TriangleMesh`, `Heightfield`, compound `parts` | Mapped to `bbox3d` primitives, meshes, terrain, and multi-shape bodies |
| `ConvexHull` | `bbox3d` caps hulls at **128 vertices, faces, and edges** (vs. Jolt's 1024) with no separate `convex_radius` padding; >128 fails loudly with `physics.hull_too_large` (`convex_radius` behavior documented and tested) |
| `Dynamic`, `Fixed`, `Kinematic`, `Upright`, `swept` CCD, sensors, `layer`/`mask`/`group`/`set_pairs`, `cast`, `overlap_sphere` | Mapped to `bbox3d` bodies, fixed-rotation dynamic, CCD, sensors, `should_collide` + negative groups, and queries |
| `Fixed`, `Hinge` | Mapped to `bbox3d` weld and revolute joints. Free axes (`>= π`) disable limits; unrepresentable finite angles (`> 0.99π` and `< π`, exceeding `bbox3d`'s `0.99π` cap) fail loudly with `physics.unsupported_joint_limits` (no silent clamping) |
| `SwingTwist` | Coordinate-converted from Sausage X-twist to `bbox3d` Z-twist. **Supported subset:** equal Y/Z cone ≤ π/2 and twist within `0.99π` (or free `>= π`). Unequal Y/Z swing or angles > π/2 fail loudly with `physics.unsupported_joint_limits` |
| `drive_joints` (`max_torque`, `effort = 0`, `.Both`) | Because `bbox3d`'s `SphericalJoint` position spring is uncapped while its velocity motor clamps torque magnitude, finite-`max_torque` `.Position` and `.Both` drives on spherical joints compute a PD target velocity fed into `bbox3d`'s torque-capped velocity motor (`max_torque == 0` disables drive and applies only `friction`, never an uncapped spring); hinge uses `bbox3d`'s native `max_spring_torque` / velocity motor |
| `SixDof` | **Unsupported.** Refused with `physics.unsupported_joint` |
| `packages/human` & `packages/human_nav` | 10 of 14 joints in [human/src/physics.blood](../../packages/human/src/physics.blood) plus `SixDof` ledge grips exceed `bbox3d`'s current `SphericalJoint` limits; `human` and `human_nav` remain `jolt`-backed until a `box3d` rig variant is built |
| Preflight (cache-safe) & atomic rollback | `sausage check` and `sausage build` validate the selected target's **cooked rig descriptors** even on cook-cache hits (never bypassed by unchanged-input/content-key shortcuts) and refuse `SixDof` or out-of-range limits for targets reaching `box3d` (updating [rig/src/check.blood](../../packages/rig/src/check.blood) advice; dual-target games separate Jolt-only rigs via pack rules or target paths). At runtime, [rig/src/doll.blood](../../packages/rig/src/doll.blood) rolls back partially created rigs on refusal |
| `capture_contacts`, `clear()`, snapshots | Sorted contacts with solver impulses; `clear()` retains colliders and resets bit-identically. Both light and self-contained snapshots serialize **`bbox3d` world state + `GeometryTable` + bridge-owned state** (`set_pairs` rules, independent collider registry including unattached colliders, ID generations, retirement state, and last-step contacts/overlaps) |

### 5. Audio: `packages/audio_baudio` (Ring 1) + native/web sinks (Ring 2)

- **`packages/audio_baudio`** (Ring 1, zero FFI): wraps `baudio`'s pure-Blood mixer and WAV/Ogg Vorbis decoders behind `platform.Audio` (plus direct `baudio` API and `audio_baudio.MixerView` inspection). Because upstream `baudio`'s internal bus buffers are private and form a plain tree (no sends/sidechain), `audio_baudio` runs one `baudio.Mixer` per logical bus (or patches `third_party/baudio` to expose public per-bus PCM block rendering) feeding a Ring 1 pure-Blood bus-graph/send/sidechain DSP stage implementing **all eight** `BusRackDesc` effects ([rack.blood](../../packages/platform/src/rack.blood), including lowpass used by `paused.mix.toml`). Oracle parity tests use explicit numeric tolerances (RMS ≤ −40 dB on 48 kHz unity-pitch mixes; documented spectral tolerance on pitched/resampled cues due to `baudio`'s linear vs. `audio.Mixer`'s Catmull-Rom resampling).
- **`packages/audio_baudio_native`** (Ring 2, native): dedicated audio output thread pumping `audio_baudio` into a bounded ring buffer (10–20 ms) over WASAPI (Windows), Core Audio (macOS), or dynamically loaded (`dlopen`) ALSA/PulseAudio on Linux (requiring patched `third_party/baudio` Linux adapters so **no** `libasound2-dev`/`libpulse-dev` is needed at compile time, emitting a clear diagnostic if no runtime library exists, and recovering cleanly on device disconnect).
- **`packages/audio_baudio_web`** (Ring 2, `wasm32`): runs the authoritative `audio_baudio` mixer in the **main WASM module** (preserving 100% synchronous `platform.Audio` semantics—dynamic loads, `seconds()`, Ogg/PCM streaming, `stream_room()`, `mix_frame()`, and bus DSP) and streams mixed stereo float PCM blocks to a minimal bounded-queue AudioWorklet processor via `MessagePort` (no `SharedArrayBuffer`), starting on the first user click/key gesture.

### 6. Browser host & multiplayer: `packages/web_host` and `packages/net_web`

#### `packages/web_host` (Ring 2, Optional, `wasm32-unknown-unknown`)
- **No WASM threads / no COOP+COEP headers** (requires a [secure context](https://developer.mozilla.org/en-US/docs/Web/API/WebGPU_API): `https://` or `localhost`).
- **Input:** physical scancodes, mouse + Pointer Lock, touch as pointer, and controllers via the browser Gamepad API (`key_label` empty when unavailable).
- **Assets (`packages/assets` on web):** decouples `packages/assets`'s pack catalog/VFS reader from `std.sys.Fs`/`std.sys.Process` so `web_host` feeds preloaded pack bytes (full required pack + patch closure, or a validated self-contained bootstrap pack) and on-demand fetched optional packs directly into the existing VFS/catalog validation.
- **Saves, options, and multi-tab ownership:** preloads IndexedDB saves and options before `sausage_start`, writes asynchronously behind with atomic replacement and backup recovery, tracks asynchronous option-save completion/failure (extending `OptionStore` or routing option writes through `SaveStore`'s queued status path), and guards multi-tab writes via the Web Locks API / BroadcastChannel. Games should still offer save export against browser eviction.
- **Randomness:** implements `std.sys.Random` over Web Crypto (`crypto.getRandomValues`) so `netcode.Host.hear` tickets work in browsers.
- **Page script:** dependency-free TypeScript **pre-bundled into Sausage releases** (game authors do not need `bun` installed).
- **Observability:** `web_host.Stats` (frame time, WASM memory, drained late GPU errors, adapter info, bytes loaded) exposed as text/JSON and via `sausage.stats()`.

#### `packages/net_web` (Ring 2, Optional, `wasm32-unknown-unknown`)
- **Same `platform.Net`, `Sockets`, and `Online` services:** two WebRTC data channels per peer (reliable+ordered; unordered with `maxRetransmits: 0`) with bounded send/receive queues and framing matching `steam.Relay` to preserve channels and interleaved reliable/sequenced-unreliable delivery. `netlab.check_transport` is refactored into a **resumable state-machine driver** usable by both synchronous native tests and async two-tab browser runs.
- **Meeting & security (all limits land in Slice 7 with the server):** rooms map to `platform.Online` lobbies (`?room=K7QF2M` → `JoinRequested`; `Sockets.host` listens; `connect("room:K7QF2M", 0, channels)` joins). `tools/rendezvous.ts` (Bun TypeScript, shipped with releases) enforces per-IP rate limits, failed-join brute-force limits, origin checks, room/member/payload caps, room ownership + TTL, and zero disk state. Peer ICE candidates are exchanged **only after the host accepts** a join; TURN uses **short-lived credentials minted by the rendezvous server** from an operator secret (never static credentials in public JS), and `relay_only` enforces `iceTransportPolicy: "relay"`, failing with `net.no_route` if no relay is configured or reachable.
- **Hidden host tab, freeze vs. discard recovery:** while hidden, the hosting page drives `sausage_tick(handle, now_ms)` from a Web Worker timer (avoiding `FixedStep`'s 4-tick-per-call starvation at 1 Hz). Recovery distinguishes two browser lifecycle cases:
  - **Prolonged freeze (tab resumes with memory intact):** once `netcode.Guest.state_now` enters its terminal silence state, guests surface "host away" and recover via ticket-based reconnection with a fresh `netcode.Guest` (honoring ticket expiry).
  - **Tab discard (authoritative host RAM lost):** guests receive an explicit match-ended / new-room transition (no authoritative server persistence is claimed).

### 7. Split `packages/runner` and native `sausage dev` on every backend

`sausage dev` stays native (no hot-reload in browsers) and runs every game on its real native-capable ingredients:

- **Split `packages/runner` into `runner_core` + backend host entries:**
  - `packages/runner_core` (Ring 2, dev-only): backend-agnostic dev loop, DVR, tape, deck, editor IPC, `fights`, `pictures`, and pure-Blood virtual pads—zero dependency on `sdl3`, `jolt`, or `audio`.
  - Backend host contract covers **all** runner interactions: window/input/keys/text/cursors/virtual-pads, GPU headless+windowed readback (`pictures.blood`, video, editor), audio mixing + source-key retention + replay fingerprint (`tape.blood`), physics light/whole/restored snapshots + retained geometry/bridge state (`outside.blood`), perf gauges, and optional Rule D direct-API adapters (`box3d_dev`).
  - Stock host entries serve common presets with zero codegen; custom/mixed targets generate `.sausage/dev/host` wiring **only** the selected target's backends, archive checks, and `provide` list. A pure-Blood game runs `sausage dev` with **zero `libSDL3.a`, zero `libJolt.a`, and zero `stb_vorbis`** (the dev hot-reload bridge in `runner_core`/`host`/`guest` retains its small internal C ABI shims; shipped pure-Blood games compile zero C).
- **Backend identity in DVR checkpoints & takes:** checkpoints and recorded takes carry a versioned backend identity tag (physics + audio backend IDs). Legacy Jolt takes stay readable; mismatched backends fail cleanly with a diagnostic before mutating live state.
- **No silent mismatch before Slice 4:** until Slice 4 lands, `sausage dev` refuses targets whose backends the current runner cannot host rather than silently running Jolt under a `box3d` game.

### Budgets

Verified as acceptance proofs (for Slice 5's browser example, re-checked after Slices 6 and 7 with audio + netcode, and Slice 9's native pure-Blood proofs):

- Browser code at most 3 MB gzipped (checked at Slice 5, re-checked after Slice 6 with audio, and after Slice 7 with audio + netcode); first pack at most 7 MB.
- At most 512 MB WebAssembly linear memory.
- Browser: 60 FPS at 1280x720 on an integrated-GPU laptop in Chrome.
- Native: `gpu_bgpu + box3d + audio_baudio` frame time within 1.25x of `sdl-jolt` on the same benchmark scene.
- `@budget(max_heap_allocs: 0)` in steady ticks on `box3d`, `gpu_bgpu` (warmed submit+present), and `audio_baudio`, verified natively.

## Rollout

| Slice | Scope / files | Needs | Acceptance proof | State |
| --- | --- | --- | --- | --- |
| 1 | `packages/box3d_api` (`caps: []`), `packages/box3d` (bridge + `WorldView` + `licenses/`), wrapper-covers-fetched notice rule in `licenses.blood`, cache-safe `rig`/`cook` preflight & rollback, expanded `physics_contract` | — | A `caps: []` game package calls `box3d_api` directly; `physics_contract` passes on Jolt and `box3d` (mixed batches, `clear()` collider retention, teleports, sensors, `179°`/free-axis/cone limit refusals, `max_torque` + effort=0 + motor-off friction + `.Both` drives, pair-rule & unattached-collider snapshot restore); 512 boxes + joints + meshes + hulls + restored snapshots match bit-for-bit native vs. `wasm32`; `@budget(max_heap_allocs: 0)` per step; shipped `licenses/` includes `bbox3d` | built |
| 2a | `third_party/` + `third_party/manifest.toml` (patches + `upstream_hash`/`patched_hash`) wired into `sync`/`closure`/`package.ts`/`release.ts`/`licenses.blood`, `packages/gpu_bgpu` (headless + windowed via `WindowHandle`), `SGS3` `discards` flag, `GpuCaps.shader_format` + **`SAUSAGE_API_VERSION` bump**, explicit `cook.Formats` + WGSL in `usual_formats()` & `shaders_gen.blood`, minimal `[targets.<name>]` per-target build/stripping | 1 *(or standalone once `licenses.blood` lands)* | Clean Blood workspace resolution & installed-release pack/sync check; v40 guest refused before binding; `render_proof` headless matches `SDL_GPU` within 2/255 with side-by-side frame times & warmed `@budget(max_heap_allocs: 0)` submit; alternating `sdl3` + `gpu_bgpu` + custom surface + optional pack + unchanged-source rig-preflight builds from one workspace; WGSL-only depth-prepass discard test; shipped `licenses/` includes `bgpu` | built |
| 2b | `packages/desktop_io` (host-neutral `StartArgs`, storage, locks, pure-Blood `SaveStore`/`OptionStore`/`AssetLoader`, clocks), `packages/window_bgpu` (patched `bgpu-window`: physical USB HID scancodes, L/R modifiers, focus loss, text events, F-keys, `poll_after`, headless mode), optional `sdl3.Session.open_window_only` (`NSView` on macOS + decoupled `present_mode`) | 2a | Windowed + headless `window_bgpu + gpu_bgpu` (zero C archives) and mixed `sdl3 + gpu_bgpu` render, resize, save/reload, and pass AZERTY/both-Shifts/Alt+Tab/text/F-key input tests | built |
| 3 | `packages/audio_baudio` (Ring 1 mixer + all 8 `BusRackDesc` DSP effects + `licenses/`), `packages/audio_baudio_native` (Ring 2 output thread + `dlopen` ALSA/PulseAudio, WASAPI, Core Audio) | 2a (`third_party/`) | Mix matches native `audio.Mixer` within documented RMS/spectral tolerance across all 8 rack effects, `paused.mix.toml`, and Ragball's mix; native playback + disconnect recovery + offline render pass with zero SDL3 audio, `stb_vorbis`, or Linux `-dev` audio packages linked; `@budget(max_heap_allocs: 0)` steady mix; shipped `licenses/` includes `baudio` | built |
| 4 | Split `packages/runner` into `runner_core` + pluggable host entries & `.sausage/dev/host`, `box3d_dev` Rule D adapter, versioned checkpoint/take backend tags, full per-target `sausage check`/`dev`/`replay` resolution + `[targets.<name>.dev]` substitutions | 1, 2b, 3 | `dev_proof` hot-reload, DVR scrub/rewind (after mesh & audio reload), fresh-process tape replay, direct `box3d_api`-only joint across reload/rollback, screenshot/editor capture, and Jolt-desktop developing a `box3d` secondary target pass with zero C archives on pure-Blood and on `sdl-jolt`; mismatched takes refused cleanly | built |
| 5 | `packages/web_host` (non-JSPI visible canvas/resize/teardown, async resumable pipeline validation, labeled late-error queue, device loss, Gamepad/Pointer Lock, Web Crypto `Random`), `packages/assets` memory-backed VFS, `wasm-ld` check in `sausage doctor`, `sausage build/run --target web` (`--web`), `examples/sandbox_web` | 1, 2a, 4 | Trapping stubs for every suspending JS import pass across visible canvas draw, resize with in-flight GPU work, and shutdown; delayed pipeline rejection during material/quality replacement preserves the previous working configuration; real-GPU proofs pass in **Chrome and at least one of Firefox or Safari**; size/memory/FPS budgets met. **Browser Go / Stop gate** | built |
| 6 | `packages/audio_baudio_web` (main-WASM mixer + Worklet PCM sink); IndexedDB `SaveStore` + async `OptionStore` + multi-tab Web Locks + on-demand optional packs in `web_host` | 3, 5 | Browser mix matches native mix (dynamic load, pre-gesture play, stream exhaustion, suspend recovery); save/options survive tab close after `Ok`; quota refusal, concurrent tabs, backup recovery, and corrupt pack tests pass; browser size re-verified ≤ 3 MB gzipped | built |
| 7 | `packages/net_web` (WebRTC), resumable `netlab.check_transport`, `tools/rendezvous.ts` with full abuse/origin/rate limits, server-minted short-lived TURN credentials, `relay_only`, `sausage_tick` hidden-tab worker | 5, 6 | Resumable `netlab.check_transport` passes between two tabs; `sandbox_netcode` runs 1 browser host + 7 guests; hidden host tab ≥ 99% ticks on time over 10 min; separate freeze-reconnect (ticket) and discard (match-ended) proofs pass; blocked P2P connects via relay; malformed/flood/brute-force joins refused; **full browser bundle (with audio + netcode)** re-verified ≤ 3 MB gzipped | built |
| 8 | Multi-preset scaffolding (`sausage new --preset blood\|sdl-jolt` + `--web` wiring), per-preset spine tests (`examples/fireflies` + pure-Blood reference), `tools/lib/verify.ts`, guide text (including `wasm-ld` setup and a Cloudflare-oriented scaling guide for Workers/Durable Objects rendezvous + Cloudflare Realtime/Calls TURN) | 4, 5, 6, 7 *(native presets need only 4; full `--web` scaffold needs 5–7)* | Generated games play, save, restart, quit, and pass `--smoke` under each native preset (and `--web` on browsers) in both a clean checkout and a freshly installed release without `build_deps.ts` | built |
| 9 | Flip `sausage new` default preset to pure-Blood (`blood`: `desktop_io + window_bgpu + gpu_bgpu + box3d + audio_baudio + audio_baudio_native`); keep `sdl-jolt`, optional `sdl3` window-only, and `games/ragball` green | 8, user sign-off | Clean-machine Linux/macOS/Windows `sausage new` + `dev` + `build` + `run` with zero `build_deps.ts`; native frame-time (≤ 1.25x `sdl-jolt`) & all browser budgets met; `games/ragball` + `compat/checks.toml` all green | built |
| 10 | WebTransport cross-play (browser ↔ dedicated native host), `wasm32-emscripten` (`sdl3` + `jolt` via `emsdk`), and/or a standalone full pure-Blood desktop window/gamepad/haptics/IME library | 5, 7 | To be specified when a game or standalone project asks for it | undecided |

Slice 1 and Slice 2a can begin in parallel (2a merges cleanly once `licenses.blood` lands); Slices 2b and 3 run in parallel after 2a; Slice 4 brings all native pure-Blood ingredients into `sausage dev` before browser work begins in Slice 5. The merger adds a browser platform to `compat/checks.toml` with Slice 5.

## Alternatives considered

- **A single walled-off "web stack" separate from native:** Forces games to develop on Jolt/`SDL_GPU` and ship on `bbox3d`/`bgpu`, blocks native mix-and-match, and makes future `emsdk` support awkward.
- **Automatic universal physics abstraction hiding Jolt vs. `bbox3d` differences:** Violates ADR 0074 Rule E—either silently drops features (`SixDof`, uneven `SwingTwist`, 128-vertex hulls, solver tuning) or traps games behind a lowest-common-denominator ceiling. Two-level honest APIs (`box3d_api` + `platform.Physics` bridge) + preflight checks avoid that wall.
- **`sdl3` window-only as the default desktop window ingredient for `blood`:** Gives desktop gamepads, haptics, IME, and cursor lock immediately, but forces every default `sausage new` project to build/link `libSDL3.a`. Defaulting `blood` to `window_bgpu` + `desktop_io` gives a genuine zero-C-archive pure-Blood stack out of the box, while keeping `sdl3` window-only one dependency swap away until a standalone pure-Blood desktop window+gamepad library exists.
- **Running `audio_baudio` inside the AudioWorklet as authoritative mixer:** Breaks `platform.Audio`'s synchronous IDs, `seconds()`, Ogg/PCM streaming, and `stream_room()` without redesigning the service; keeping the mixer in main WASM and using the Worklet as a thin PCM ring sink preserves full parity with no `SharedArrayBuffer`.
- **Flipping `sausage new` to pure-Blood on day 1:** Premature while `bgpu`, `bbox3d`, and `baudio` are days old. Gating Slice 9 on full proofs and user sign-off protects existing games (`games/ragball`).
- **`SDL_GPU` WebGPU + Jolt via Emscripten first:** Experimental/unreleased in SDL3, requires Asyncify and Emscripten C++, and delivers none of the pure-Blood desktop benefits. Remains possible in Slice 10.
- **Direct browser WebGPU bindings without `bgpu`:** Saves most of `bgpu`'s ~1.5 MB gzipped footprint, but loses native `gpu_bgpu` parity. Remains the fallback if Slice 5 misses the size budget.
- **WebSockets or pixel streaming for browser play:** WebSockets suffer head-of-line blocking and require a central traffic server; pixel streaming costs a GPU per player.

## Limits & risks

- **Pre-mortem — upstream libraries stall or churn:** One author wrote `bgpu`, `bbox3d`, and `baudio` within days. *Mitigation:* pinned `third_party/` + lock hashes, thin wrapper packages, MIT licenses allowing forks, and native Slices 1–4 proven before browser investment.
- **Pre-mortem — `third_party/` vendoring and local patch drift:** Carrying local patches (`bgpu-window` input, `bgpu` Vulkan queue & non-JSPI web HAL, `baudio` Linux `dlopen`) adds maintenance overhead compared to plain `.Git` deps. *Mitigation:* `third_party/manifest.toml` verifies both `upstream_hash` and `patched_hash`, and patches are contributed upstream so vendoring can shrink once merged and if Blood allows audited `std.Unsafe` on `.Git` deps.
- **Pre-mortem — Chrome-only WebGPU reach or JSPI leak in `bgpu`:** If `bgpu`'s web surface resists non-suspending present/resize/teardown or breaks on Firefox and Safari, browser reach collapses. *Mitigation:* Slice 5 runs trapping stubs for every suspending JS import and tests Chrome + Firefox + Safari on real GPUs before Slices 6–7 begin.
- **Pre-mortem — two-physics divergence & `human` kit compatibility:** A game keeping `jolt` on desktop and `box3d` on web will differ in ragdolls and joint limits (`SixDof`, uneven `SwingTwist`, `0.99π` finite limits, 128-vertex hulls), and `packages/human` + `packages/human_nav` require `jolt` today. *Mitigation:* the pure-Blood preset uses `box3d` on both desktop and web; dual-stack games use explicit target packages and compile-time replacements, and `sausage check`/`build` preflight catches unsupported rigs even on cook-cache hits.
- **Pre-mortem — strict NATs or abusive peers on WebRTC:** Strict NATs block direct P2P and public rooms invite brute-force/flooding. *Mitigation:* Slice 7 ships all rate/origin/brute-force limits with `tools/rendezvous.ts`, defers IP exchange until host acceptance, mints short-lived TURN credentials server-side, and emits `net.no_route` when relay-only cannot connect.
- **Performance:** Single-threaded WASM physics ran ~3.7x slower than native in the trial; heavy active-ragdoll scenes like Ragball are not promised in browsers.
- **Not in this ADR:** phones, WebGL2, WASM threads (`SharedArrayBuffer`), browser voice comms, browser mods, Steam on web, `packages/human` on `box3d`, desktop gamepads/IME under `window_bgpu` (opt into `sdl3` window-only today), pure-Blood desktop networking (desktop `net` still uses ENet), and browser ↔ native cross-play (Slice 10, `undecided`).
- **Security:** Browser targets require a secure context (`https://` or `localhost`) and `wasm-unsafe-eval` under CSP. `tools/rendezvous.ts` is the only new internet-facing listener.

## As built

### Slice 1

- [The shared contract](../../examples/box3d_proof/src/physics_contract_tests.blood) runs against both backends. Jolt and rig are test dependencies of the example, so the WebAssembly build still has no host imports.
- Box3D hulls are sharp. A nonnegative `convex_radius` distinguishes collider registrations without changing their geometry. Heightfields use upward-facing triangles at the authored sample positions.
- Light frames share the originating world’s append-only solver geometry table. Both frame types include the bridge registry, including unattached colliders. Whole frames carry their own solver geometry and can restore into another world.
- Hinge drives in `.Both` mode divide the torque budget equally between spring and velocity motor. Spherical drives use a single capped velocity motor.
- [The parity proof](../../tools/box3d_proof.ts) hashes 60 frames and repeats the last 30 after restore. It uses two distance joints, one rigid and one sprung, plus a hull falling on a mesh.

### Slice 2a

- [The native adapter](../../packages/gpu_bgpu/src/session.blood) owns the device. A caller supplies a window handle or asks for an offscreen RGBA8 screen. The driver and the shader language are independent. A Vulkan device can report WGSL.
- [The proof](../../examples/render_proof/src/bgpu_tests.blood) compares every channel of a 160×120 lit scene within 2/255. On Linux, 30 warmed frames including one final readback averaged 0.232 ms on SDL and 0.166 ms on bgpu. These are local measurements of that scene. The separate Vulkan window test budgets zero Blood heap allocations for a warmed triangle draw, submission and presentation. The cutout test checks the actual depth and scene passes with WGSL alone.
- Run `blood run examples/render_proof -- --bgpu` to watch the camera orbit the red box. Resize the window and press Escape to close it. With `--smoke` it prints the counters after 30 frames and exits. The proof owns its window directly through bgpu-window. The game-facing window and input adapter belongs to Slice 2b.
- Adding WGSL to the generated shaders grew their combined payload from 1,231,952 to 1,658,988 bytes. An optional pack containing one custom surface grew from 110,917 to 151,933 bytes. In a fresh project using a packaged engine, alternating named SDL and bgpu builds produced byte-identical optional packs. The latter shipped WGSL alone in its built-in shaders and both bgpu notices.
- [The vendor manifest](../../third_party/manifest.toml) lists the paths replaced in the selected upstream tree. For each, `third_party/patches/bgpu/<path>.before` holds the original. Both digests cover sorted lines of the form `sha256  relative/path` terminated by a newline. The runtime sources keep their upstream line endings.

### Slice 2b

- [The desktop proof](../../examples/desktop_proof/src/main.blood) uses the two bgpu adapters and no engine C archives. Run `blood run examples/desktop_proof -- --trace`. Move with WASD or the arrows. Space or F1 changes the colour, F5 saves it, F9 loads it and F2 switches between play and typing. Escape exits. `--smoke` runs offscreen and `--window-smoke` opens a window. Both save, change and reload the colour during 30 frames.
- [Input](../../packages/window_bgpu/src/input.blood) keeps USB positions separate from layout characters. Poll input before draining window events. A poll takes at most 256 native events and keeps up to 64 key events with whole UTF-8 characters. Focus loss releases held controls. The host resizes its GPU surface when the window reports a new nonzero pixel size.
- [Desktop storage](../../packages/desktop_io/src/storage.blood) uses a lifetime file lock and synchronous atomic writes with one backup. The [asset reader](../../packages/desktop_io/src/loader.blood) owns its library on a worker thread, decodes PNGs and passes compressed audio to the audio service. Startup diagnostics use stderr when no native dialog is available.
- [SDL window-only mode](../../packages/sdl3/src/session.blood) keeps SDL input, pads and window management. Pass its borrowed native window to `gpu_bgpu.Session.native` and close the GPU first. [The mixed test](../../examples/render_proof/src/bgpu_tests.blood) renders after resize and checks a disk round trip. Linux X11 was exercised under Xvfb. Wayland, Windows and macOS still need native verification.

### Slice 3

- Run `blood run examples/audio_proof` for a silent stereo check. Add `-- --listen` at low volume to hear four short tones, first left and right, then left and right with the high frequencies filtered out. [The proof](../../examples/audio_proof/src/main.blood) reports the device and mixer counters.
- [The mixer](../../packages/audio_baudio/src/mixer.blood) owns one baudio voice pool. A local patch renders dry stems into caller storage for [the rack](../../packages/audio_baudio/src/rack.blood). The game thread owns the mixer and calls [Output.pump](../../packages/audio_baudio_native/src/output.blood) frequently enough to keep the 15 ms FIFO supplied. The native worker takes up to 5 ms at a time and retries failed devices. Linux loads PulseAudio and ALSA at runtime.
- [Ogg streams](../../packages/audio_baudio/src/ogg.blood) retain the compressed bytes. Opening checks page checksums and packet timing and records where to resume for seeks and loops. Rendering decodes packets into a bounded source-frame queue without heap allocations. Crossfades use a second reader that takes over after the overlap. [Mixer tests](../../packages/audio_baudio/src/mixer_tests.blood) cover a 44.1 kHz stream with over 256 MiB of decoded samples. The offline oracle compares 8 kHz playback, seeks, loops and crossfades within 0.01 full-scale RMS.
- [The oracle tests](../../examples/audio_proof/src/parity_tests.blood) compare the settled stereo signal for each effect and the Sfx settings in the pause and slow-motion snapshots. At unity pitch the RMS difference must stay within 0.01 full scale. At 1.25× pitch the amplitudes at 1.25 and 7.5 kHz must stay within 6% of the Catmull-Rom reference. These tests do not cover every transition or resampling ratio.

### Slice 4

- [packages/runner_core](../../packages/runner_core/src/backend.blood) splits the dev loop, DVR, tape, deck, editor IPC, core-owned pure-Blood virtual pads and versioned 20-byte checkpoint/take backend tags (`WITH_BACKEND`, refusing mismatches with `loop.other_backend` and `take.json`/footer disagreements with `loop.bad_take` before mutating live state) behind a frozen 151-op `@indirect` pure-Blood contract (`BACKEND_ABI = 1`) with seven provider packages (`runner_sdl`, `runner_bgpu`, `runner_sdl_bgpu`, `runner_jolt`, `runner_box3d`, `runner_audio`, `runner_baudio`), stock `runner` (`sdl-jolt`) and `runner_blood` (pure-Blood), and [packages/box3d_dev](../../packages/box3d_dev/src/box3d_dev.blood) (`SAUSAGE_BOX3D_ABI = 2`, `SAUSAGE_API_VERSION` unchanged at 41).
- [packages/box3d](../../packages/box3d/src/snapshot.blood) serializes checksummed light and whole snapshots (`SNAPSHOT_FORMAT = 2`) with atomic temporary-solver invariant validation before commit and read-only held-world guards (`physics.read_only`); [packages/audio_baudio](../../packages/audio_baudio/src/checkpoint.blood) adds live-ID-preserving light/whole snapshots, PCM stream restoration, `replay_hash`, source retention, bus meters and auditioning, while [packages/audio_baudio_native](../../packages/audio_baudio_native/src/output.blood) keeps its FIFO supplied across 60/30 Hz cadences and recovers across transient disconnects.
- [packages/cli](../../packages/cli/src/backends.blood) resolves dev hosts, checks, staging (stripping `test_deps` from staged manifests) and replay preflight per target with `[targets.<name>.dev]` substitutions and `.sausage/dev/host` generation.
- [examples/dev_proof](../../examples/dev_proof/src/stacks.blood) passed **32/32** on `--stacks` (hot reload, exact-tick DVR scrub/rewind behind mesh & audio reload on both pure-Blood and `sdl-jolt`, fresh-process tape replay, `box3d_api.Direct` joint across reload/rewind + held-world refusal, Jolt desktop developing a `box3d` secondary target, cross-backend take refusals, and zero native C archives from a bare engine copy), plus **30/30** on `--code --stack blood`, **10/10** on `--replay --stack blood`, and **18/18** on `--edit --stack blood`.

### Slice 5

- [The vendored WebGPU step host](../../third_party/bgpu/pkg/bgpu-hal/web/bgpu.js) awaits the adapter and device outside WASM, replaces suspending bootstrap/present/wait/teardown calls with synchronous step imports, releases presented canvas handles without destroying frame textures, defers object destruction across submissions by JS reference and instance epoch, and checks both `'internal'` and `'validation'` WebGPU error scopes per generation-tagged pipeline ticket.
- [Memory-backed packs](../../packages/assets/src/memory.blood) share catalog, stack-order, optional-pack problem and content checks with disk sessions without importing `std.sys.Fs` or `std.sys.Process`.
- [packages/web_host](../../packages/web_host/web/index.ts) drives `sausage_start`, `sausage_frame`, `sausage_tick` and `sausage_stop` with no JSPI, `SharedArrayBuffer` or COOP/COEP headers, wires physical scancodes, simultaneous mouse buttons, 0.15-dead-zone gamepads, Pointer Lock, Web Crypto `std.sys.Random` and `window.sausage.stats()`, and preserves original WASM trap errors on teardown.
- [sausage build/run --web](../../packages/cli/src/web.blood) and [sausage doctor](../../packages/cli/src/toolchain.blood) resolve `wasm-ld` (LLD ≥ 18, honoring `BLOOD_WASM_LD` and Rust's sysroot fallback), emit `build/web/` with WGSL-stripped packs, `game.json`, `sausage.js` and `licenses/`, and serve over loopback `127.0.0.1` without Bun; [tools/lib/package.ts](../../tools/lib/package.ts) pre-bundles `packages/web_host/dist/sausage.js` into releases.
- [tools/web_proof.ts](../../tools/web_proof.ts) passed three consecutive runs in both Chrome for Testing and Firefox 162 on Linux NVIDIA Vulkan under Xvfb: 0 calls to all six suspending JSPI imports, visible lit 3D rendering, in-flight resize, delayed rejection rollback for surfaces, materials and quality, drained late WebGPU errors, Web Crypto entropy, exact teardown handle counts (`2` before `host.close()`, `0` after), `2,210,787` B combined gzipped code (≤ 3 MB), `176,906` B first pack (≤ 7 MB) and `16.8` MB peak WASM linear memory (≤ 512 MB). Integrated-GPU laptop 60 FPS remains to be measured on target hardware.

### Slice 6

- [packages/audio_baudio_web](../../packages/audio_baudio_web/web/bridge.ts) runs authoritative `audio_baudio.Mixer` in main WASM and streams stereo f32 PCM blocks over `MessagePort` to a bounded `AudioWorkletProcessor` with gesture unlock, sample-rate checking, worklet error recovery and suspend/resume handling. [tools/audio_web_proof.ts](../../tools/audio_web_proof.ts) verified 103,680 PCM frames at 0 RMS error with 0 underruns and 0 overruns in both Chrome and Firefox (`2,261,559` B combined gzipped code).
- [web_host storage & optional packs](../../packages/web_host/web/storage.ts) preloads IndexedDB saves and options before `sausage_start`, writes primary and backup atomically in one transaction (validating inner save containers before rotating over good backups), queues late `OptionStore.poll_status()` failures, coordinates multi-tab writes via Web Locks + `BroadcastChannel`, and mounts on-demand optional packs via `assets.MemorySession.stage_optional` / `publish`. [tools/web_storage_proof.ts](../../tools/web_storage_proof.ts) passed all 8 stages (persistence across reload, backup recovery, damaged import, simulated `QuotaExceededError`, two tabs, atomic failed delete, on-demand optional pack and corrupt/missing pack refusal) in both Chrome and Firefox (`2,261,788` B combined gzipped code).

### Slice 7

- [packages/netlab/src/contract.blood](../../packages/netlab/src/contract.blood) provides a non-blocking `ContractDriver` (`both` and one-sided `side(0|1)`) with explicit phase markers and one-event-per-step bounds, compiling to `wasm32` with zero host imports while keeping synchronous `check_transport` unchanged.
- [tools/rendezvous.ts](../../tools/rendezvous.ts) is a zero-disk, dependency-free Bun WebSocket room and signaling server with per-IP rate limits, failed-join brute-force lockouts, `Origin` allowlists, payload/room/member caps, host-token ownership, idle/age TTLs, acceptance-gated SDP/ICE exchange, and server-minted short-lived HMAC-SHA1 TURN credentials.
- [packages/net_web](../../packages/net_web/web/bridge.ts) implements `platform.Net`, `Sockets` and `Online` over reliable and unreliable WebRTC data channels with `steam.Relay` framing, per-peer queue/held byte isolation with largest-holder eviction, `relay_only` (`iceTransportPolicy: "relay"` / `net.no_route`), and [createHiddenTickDriver](../../packages/net_web/web/worker.ts) for hidden-tab `sausage_tick`. [tools/net_web_proof.ts](../../tools/net_web_proof.ts) passed in both Chrome and Firefox: two-tab `ContractDriver` direct and over real local `coturn`, 1 host + 7 guests sync, 300/300 hidden worker ticks (5 s CI window; 10 min via `NET_WEB_LONG=1`), 7/7 freeze→ticket reconnects, 7/7 host-discard transitions, `net.no_route` on missing relay, and **`2,378,966` B** full combined browser bundle gzipped (graphics + physics + audio + netcode + unified 14.1 KB `sausage.js`, ≤ 3 MB).

### Slice 8

- [sausage new](../../packages/cli/src/scaffold.blood) accepts `--preset blood|sdl-jolt` (default remains `sdl-jolt` until Slice 9) and composable `--web`, sharing one gameplay spine across `sdl-jolt`, pure-Blood `blood` (zero C archives, non-fatal audio fallback when no output device exists) and `web_app` (with `web_host.SaveStore`/`OptionStore` + `Keeper`, `audio_baudio_web`, `gpu_bgpu` and `box3d`).
- [tools/lib/verify.ts](../../tools/lib/verify.ts), [tools/preset_verify.test.ts](../../tools/preset_verify.test.ts) and [tools/release/Dockerfile](../../tools/release/Dockerfile) (`wasm-ld` symlinked from `lld-19`) verify archive-free `blood` and `--web` builds, tests and `--smoke` runs with zero `vendor/` or `build_deps.ts`.
- Guides in `packages/cli/src/guide_*.blood` and all 40 files in `skills/sausage/references/` cover presets, `wasm-ld`/`BLOOD_WASM_LD`, `sausage build/run --web`, self-hosted `tools/rendezvous.ts` and Cloudflare Workers/Durable Objects + Cloudflare Realtime/Calls TURN scaling.

### Slice 9

- [sausage new](../../packages/cli/src/scaffold.blood) now defaults to `--preset blood` (`desktop_io + window_bgpu + gpu_bgpu + box3d + audio_baudio + audio_baudio_native`, zero C/C++ archives, zero `build_deps.ts`), while `--preset sdl-jolt` and optional `sdl3` window-only remain supported. Updated [help.blood](../../packages/cli/src/help.blood), [guide_spine.blood](../../packages/cli/src/guide_spine.blood), [guide_start.blood](../../packages/cli/src/guide_start.blood), [guide_releases.blood](../../packages/cli/src/guide_releases.blood), [skills/sausage/references/](../../skills/sausage/references/README.md), [spine_tests.blood](../../packages/cli/src/spine_tests.blood), [tools/lib/verify.ts](../../tools/lib/verify.ts) (verifying both the default pure-Blood starter + `sausage dev` live reload and explicit `--preset sdl-jolt`), and SDL-specific `dev_proof` fixtures ([copies.blood](../../examples/dev_proof/src/copies.blood), [mods.blood](../../examples/dev_proof/src/mods.blood)) while `dev_proof --spine` exercises the pure-Blood default.
- Verified on Windows (`windows-x64`) from a checkout with zero `vendor/` archives and zero `build_deps.ts`: `SAUSAGE_TEST_PRESETS=1 bun test tools/preset_verify.test.ts` passed (1,871 assertions covering default `sausage new --web`, `check`, `test`, `build --release`, `--smoke 30`, `build --web` and WASM exports), default `sausage new` + `sausage dev --headless` + live edit hot-reload + `dvr export` + `look` + `dev --stop` + `loop run` passed end to end, `examples/desktop_proof -- --smoke` and `examples/audio_proof` passed, `bun tools/box3d_proof.ts` matched bit-for-bit native Windows ↔ `wasm32` (`698907510627754895`), and hands-on native Windows + browser WebGPU play of a pure-Blood Box3D game succeeded.
- Fixed four Windows portability edges surfaced during verification: `.gitattributes` (`third_party/** -text` preserving upstream `baudio`/`bgpu` hashes), LF normalization in [tools/sync_guides.ts](../../tools/sync_guides.ts), CRLF-safe `package.lock` assertion in [cli_tests.blood](../../packages/cli/src/cli_tests.blood), and awaiting `child.exited` before temp-dir cleanup in [tools/rendezvous.test.ts](../../tools/rendezvous.test.ts).
- Linux verification on this branch covered `dev_proof --stacks` (32/32), `games/ragball` (47/47), solo native frame time (`blood` 0.63× `sdl-jolt`, ≤ 1.25×), and Chrome + Firefox real-GPU proofs (`2,378,966` B combined gzipped browser bundle ≤ 3 MB). Clean-machine macOS (`macos-arm64`) verification remains to be run on a macOS runner.
