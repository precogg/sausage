# ADR 0114: Composable Backend Ingredients, Pure-Blood Default Preset, and Browser Targets

- **Date:** 2026-12-28
- **Status:** Proposed
- **Builds on:** [ADR 0001](0001-three-ring-workspace-and-dependencies.md), [ADR 0035](0035-wgsl-shaders.md), [ADR 0062](0062-netlab-chaos-and-multi-peer-harness.md), [ADR 0068](0068-steamworks-shim.md), [ADR 0069](0069-shaders-for-direct3d-12-and-metal.md), [ADR 0074](0074-core-and-optional-modules.md), [ADR 0079](0079-netcode.md), [ADR 0083](0083-the-spine-of-a-game.md), [ADR 0089](0089-content-packs-vfs-and-streaming.md), [ADR 0104](0104-releases-versioning-and-installation.md), [ADR 0110](0110-metal-shaders-by-default.md)
- **Amends:** (on acceptance)
  - [ADR 0001](0001-three-ring-workspace-and-dependencies.md) and `AGENTS.md`: adds new Ring 1 (`box3d`, `audio_baudio`) and Ring 2 (`window_bgpu`, `gpu_bgpu`, `audio_baudio_native`, `audio_baudio_web`, `web_host`, `net_web`) packages and allows multiple production entry packages
  - [ADR 0069](0069-shaders-for-direct3d-12-and-metal.md) and [ADR 0110](0110-metal-shaders-by-default.md): adds `wgsl` to `cook.Formats` and default cooked formats, adds cooked `discards` metadata (`SGS3`), and strips shaders per target's GPU ingredient
  - [ADR 0074](0074-core-and-optional-modules.md): updates the package taxonomy, generalizes Rule D's `.sausage/dev/host` from additive modules to pluggable core backends via `runner_core`, and reaffirms Rule E (honest interfaces over leaky universal abstractions)
  - [ADR 0083](0083-the-spine-of-a-game.md): allows preset-specific host entry templates sharing one gameplay spine
  - [ADR 0104](0104-releases-versioning-and-installation.md): includes `third_party/` vendored Blood sources and pre-bundled browser runtime/rendezvous assets in engine releases

## Open questions

1. **Name for the C/C++ native preset (`sdl3` `SDL_GPU` + `jolt` + `audio`)?** Once proven (Slice 9), the pure-Blood preset (`window_bgpu` + `gpu_bgpu` + `box3d` + `audio_baudio` + `audio_baudio_native` on desktop—zero C/C++ archives in shipped games—and `web_host` + `gpu_bgpu` + `box3d` + `audio_baudio` + `audio_baudio_web` + `net_web` in the browser) becomes the default for `sausage new`. Games needing full desktop gamepads/haptics/IME today can swap in optional `sdl3` (window-only); games targeting consoles or tuned for Jolt active ragdolls (such as `games/ragball`) use the C/C++ preset or custom wiring. *(Recommended: `console` or `sdl-jolt`—pick one name before Slice 8.)*
2. **Step-driven frame loop instead of JSPI?** `bgpu`'s own web demo pauses WebAssembly to wait on the browser via JSPI, which [caniuse](https://caniuse.com/wf-wasm-jspi) lists for Chrome and Edge only. Driving frames from the host (`sausage_start`, `sausage_frame`, `sausage_tick`, `sausage_stop`) avoids JSPI on `wasm32-unknown-unknown`, avoids Asyncify if `sdl3`/`jolt` ever run under Emscripten, and wraps trivially in a native `while` loop. *(Recommended: yes.)*
3. **Browser play over WebRTC first, WebTransport later?** WebRTC lets one player's tab host, matching ADR 0079. WebTransport needs a dedicated server, which no Sausage game has yet. *(Recommended: WebRTC first; WebTransport stays `undecided` until a game wants dedicated servers.)*
4. **Who runs the rendezvous and relay servers?** Two browsers need a signaling server to meet, and strict NATs need a TURN relay. *(Recommended: Sausage ships `tools/rendezvous.ts` for each game to self-host and issue short-lived TURN credentials from an operator-supplied secret. Sausage hosts neither.)*
5. **Gate browser-only work after Slice 5, and the default-preset flip after Slice 8?** `bgpu`, `bbox3d`, and `baudio` are days old. Native slices 1–4 pay off on desktop regardless of browser results; browser-only slices 6–7 proceed only if Slice 5 passes real-GPU browser proofs (Chrome + at least one of Firefox or Safari), and flipping `sausage new`'s default (Slice 9) requires explicit user sign-off on full native + web proofs and benchmarks. *(Recommended: yes.)*

## Context

Sausage currently ships desktop games through `SDL_GPU` ([gpu.c](../../packages/sdl3/csrc/gpu.c)), C++ `JoltPhysics` ([packages/jolt](../../packages/jolt/package.blood)), `SDL_AudioStream` + `stb_vorbis` ([packages/audio](../../packages/audio/package.blood)), and ENet ([packages/net](../../packages/net/package.blood)). None reaches `wasm32-unknown-unknown` directly:

- **`SDL_GPU`:** we vendor SDL 3.4.23 (Vulkan, Direct3D 12, Metal). An [experimental WebGPU backend](https://github.com/libsdl-org/SDL/pull/16020) merged on 2026-11-28 lists busy waiting, a leak, and missing thread safety, and [requires Asyncify](https://github.com/libsdl-org/SDL/pull/16853).
- **Jolt and our C shims** require libc, absent on Blood's `wasm32-unknown-unknown` target.
- **ENet** requires UDP sockets, unavailable in browsers.

Three pure-Blood libraries now cover graphics, physics, and audio across **both native desktops and browsers**:

- **[bgpu](https://github.com/Joseluk/bgpu)** (pinned baseline `v0.1.4`, `b8861d3`): a Blood port of `wgpu` supporting Vulkan, Direct3D 12, Metal, and OpenGL on desktop plus WebGPU in browsers, alongside `bgpu-window` (minimal Win32/X11/Wayland/AppKit windows returning `bgpu_core.WindowHandle`—currently layout-dependent keys, merged Shift, no focus-loss/text events, and no gamepads/haptics/cursor-lock/fullscreen/IME).
- **[bbox3d](https://github.com/Joseluk/bbox3d)** (pinned baseline `v0.2.3`, `324e58d`): a pure-Blood 3D physics engine (zero FFI, bit-exact native ↔ WebAssembly) with spheres, capsules, convex hulls (up to 128 vertices/faces/edges), triangle meshes, terrain, compounds, CCD, 13 joint kinds, sensors, casts, and snapshots.
- **[baudio](https://github.com/Joseluk/baudio)** (pinned baseline `f153bb3`): a pure-Blood audio mixer with zero host capabilities in its core (voices, nested buses with volume/fade/pause, spatial audio, streaming, WAV/Ogg Vorbis/FLAC/MP3 decoders), native OS device adapters (WASAPI, ALSA/PulseAudio, Core Audio), and a browser AudioWorklet bridge.

### Verified codebase constraints

1. **`packages/sdl3` couples windowing, `SDL_GPU`, and desktop host utilities.** [session.blood](../../packages/sdl3/src/session.blood) and [sdl3_shim.c](../../packages/sdl3/csrc/sdl3_shim.c) couple `SDL_Window` to `SDL_GPUDevice`, and [window.c](../../packages/sdl3/csrc/window.c) routes `present_mode` straight into `w->gpu`. Furthermore, the game template ([main.blood](../../packages/cli/templates/game/app/src/main.blood)) depends on `sdl3` for `StartArgs`, `find_storage`, second-copy locking, `SaveStore`, `OptionFile`, `AssetLoader`, `tell_player`, clocks, and headless smoke capture.
2. **`packages/gpu` and `packages/cook` assume SPIR-V is always present.** [shader.blood](../../packages/cook/src/shader.blood) emits `SGS1` whenever one code remains and unconditionally keeps SPIR-V; [device.blood](../../packages/gpu/src/device.blood) reads every `SGS1` as SPIR-V, rejects `SGS2` without `.Spirv`, scans SPIR-V opcodes in `shader_discards()`, and infers `ShaderFormat` solely from `GpuDriver`. [assets.blood](../../packages/cli/src/assets.blood) strips formats by host OS globally across the workspace rather than per target.
3. **`packages/runner` statically links `sdl3`, `jolt`, and `audio`, and `sausage sync`/`modules` are workspace-wide.** [packages/runner/package.blood](../../packages/runner/package.blood), [exports.blood](../../packages/runner/src/exports.blood), [window_exports.blood](../../packages/runner/src/window_exports.blood), [seats.blood](../../packages/runner/src/seats.blood), and [outside.blood](../../packages/runner/src/outside.blood) directly depend on concrete backends (including light/whole physics snapshots, sound source keys, replay fingerprints, and SDL virtual pads). [closure.blood](../../packages/cli/src/closure.blood) and [modules.blood](../../packages/cli/src/modules.blood) compute one workspace-wide union rather than per-target providers.
4. **Blood 0.0.25 FFI, `std.Unsafe`, and vendoring boundaries.** Blood 0.0.25 permits `allow_ffi: true` (and `allow_callbacks`) on fetched `.Git` dependencies, while restricting **`std.Unsafe`** to local workspace members (`bgpu`, `bgpu-window`, and `baudio`'s WASAPI/Core Audio adapters use `std.Unsafe`). Meanwhile [sync.blood](../../packages/cli/src/sync.blood) only enumerates `packages/*` and skips `vendor/`, [package.ts](../../tools/lib/package.ts) only packs `packages/` and `shaders/`, [release.ts](../../tools/release.ts) enforces engine `VERSION` on all `packages/*`, and [licenses.blood](../../packages/cli/src/licenses.blood) expects licenses beside fetched `package.blood` (whereas upstream repos keep `LICENSE` at repo root).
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

**Not shown by this:** visible canvas presentation without JSPI (upstream `bgpu-hal/web/surface.blood` currently calls `Js.next_frame()`, an async promise—addressed in Section 2 & Slice 5), real GPUs, Firefox, Safari, native windowed `gpu_bgpu`, `baudio` device output, or combined audio+netcode WASM size.

## Decision

### 1. Composable ingredients, distinct package names, and presets

Browser support is **not** a separate walled-off stack. Every backend is an independent **ingredient** running on every platform it can support; **presets** only scaffold a sensible set of ingredients into `package.blood` (ADR 0074 Rule C). Each package belongs to **one ring** and has a name distinct from upstream packages and game targets:

| Domain / Service(s) | Engine Package | Runs on | Ring | Tier | Dev / Reload |
|---|---|---|---|---|---|
| Host-neutral desktop utilities (`StartArgs`, storage dirs, locks, pure-Blood `SaveStore`/`OptionStore`/`AssetLoader`, clocks) | **`desktop_io`** | Native | 1 (`std.sys.*`) | Optional | Steady dev host |
| Window, Input, Host (zero-C desktop) | **`window_bgpu`** (over `bgpu-window`) | Native | 2 | Optional | Steady dev host |
| Window, Input, Haptics, Host, Storage, Loader (full desktop) | `sdl3` (full or window-only) | Native *(future: `emsdk`)* | 2 | Optional | Steady dev host |
| Browser host (`Window`, `Input`, `Host`, `Assets`, `AssetLoader`, `SaveStore`, `OptionStore`, `Random`) | **`web_host`** | `wasm32-unknown-unknown` | 2 | Optional | Browser build only (dev stays native) |
| `Gpu` | **`gpu_bgpu`** (over `bgpu`, window-agnostic) | Native **and** `wasm32-unknown-unknown` | 2 | Optional | Steady dev host |
| `Gpu` | `sdl3` (`SDL_GPU`) | Native *(future: `emsdk`)* | 2 | Optional | Steady dev host |
| Physics (direct `box3d` API + `platform.Physics` bridge) | **`box3d`** (over `bbox3d`) | Native, `wasm32-unknown-unknown`, `emsdk` | 1 (zero FFI) | Optional | Steady dev host (+ Rule D `box3d_dev` for direct API) |
| Physics (`jolt` + `platform.Physics`) | `jolt` | Native *(future: `emsdk`)* | 2 | Optional | Steady dev host |
| Audio mixer + Ring 1 bus DSP (`platform.Audio` + direct API) | **`audio_baudio`** (over `baudio`) | Native, offline, `wasm32-unknown-unknown` | 1 (zero FFI) | Optional | Steady dev host (offline or with sink) |
| Audio native OS device thread/sink | **`audio_baudio_native`** | Native | 2 | Optional | Steady dev host |
| Audio browser Worklet sink | **`audio_baudio_web`** | `wasm32-unknown-unknown` | 2 | Optional | Browser build only |
| Audio (`SDL_AudioStream` + `stb_vorbis`) | `audio` | Native *(future: `emsdk`)* | 2 | Optional | Steady dev host |
| `Net`, `Sockets`, `Online` | `net`, `steam` | Native | 2 | Optional | Rule D (`net_dev`) |
| `Net`, `Sockets`, `Online` | **`net_web`** (WebRTC + rendezvous) | `wasm32-unknown-unknown` | 2 | Optional | Browser build / multi-tab tests |

#### Honest interfaces (reaffirming ADR 0074 Rule E)

Switching stacks does not need to be automatic behind a leaky lowest-common-denominator wall where games get stuck:

- **Shared Ring 1 services where contracts fit** (`platform.Gpu`, `platform.Audio`, `platform.Net`/`Sockets`/`Online`, `platform.Window`/`Input`/`Host`, and the documented supported subset of `platform.Physics` for cross-cutting kits like `camera` and `scene_physics`), with loud `core.Diagnostic` refusals or cook/check-time errors for unsupported features—never silent no-ops.
- **Direct typed APIs per backend** (especially `box3d` vs. `jolt`), so games targeting multiple stacks use separate target packages (e.g. `app/` and `web_app/`) and compile-time/module replacements wherever solver or platform behavior diverges.

#### Presets and the pure-Blood default

- **Pure-Blood preset (`blood`, target default once Slice 9 passes):**
  - Desktop (`app/`): `desktop_io` + `window_bgpu` + `gpu_bgpu` + `box3d` + `audio_baudio` + `audio_baudio_native` — **zero C/C++ archives and zero C code in shipped games** (no `build_deps.ts` required). Games needing desktop gamepads, haptics, IME, or 3D cursor lock today swap `window_bgpu` → optional `sdl3` (window-only) until a standalone pure-Blood desktop window+gamepad library exists.
  - Browser (`web_app/`): `web_host` (including the Web Gamepad API and Pointer Lock) + `gpu_bgpu` + `box3d` + `audio_baudio` + `audio_baudio_web` + `net_web`.
- **C/C++ native preset (`sdl-jolt` / `console`; stays default until Slice 9, opt-in thereafter):**
  - Desktop (`app/`): `sdl3` (`SDL_GPU` + window/gamepads/haptics) + `jolt` + `audio` + `net` (+ optional `steam` / `voice_native`), for consoles and Jolt-tuned active-ragdoll games (`games/ragball`).
- **Custom combinations:** any target-compatible mix wired in `package.blood` works directly (e.g. `sdl3` window-only + `gpu_bgpu` + `box3d` + `audio_baudio_native`).

#### Multi-target `sausage.toml`, per-target resolution, and `third_party/` vendoring

- **Manifest:** `[targets] ship = "app"` stays backwards-compatible. Additional targets use named tables under `[targets.<name>]` (refusing reserved `[targets]` keys such as `game`, `state`, `show`, `editor`, `rules` with a diagnostic):

  ```toml
  [targets]
  ship = "app"

  [targets.web]
  package = "web_app"
  platform = "wasm32"   # native | wasm32 | future: wasm32-emscripten
  # Optional overrides if this target uses a different reload root or native dev substitution:
  # game = "game_web"
  ```

- **Per-target checks & builds:** `sausage sync` stages the workspace union, while `sausage check`, `sausage build --target <name>` (`--web` shorthand for `--target web`), `sausage run --target <name>`, archive checks, license checks, dev-in-ship checks, and backend selection for `sausage dev --target <name>` resolve **strictly from the selected target's reachable dependency graph** (never from workspace-wide `sausage.lock`). Incompatible packages fail with `check.target_incompatible`, showing the chain and compatible alternatives. When a target includes both `sdl3` and `gpu_bgpu`, `gpu_bgpu` selects `sdl3` in window-only mode (or explicit target provider config disambiguates).
- **Vendoring under `third_party/` & licenses:**
  - Pure-Blood `bbox3d` pins in `package.lock` (tag, commit, hash).
  - Packages whose transitive tree needs `std.Unsafe` (`bgpu` + `bgpu-window`, and the `baudio` source tree kept intact as one workspace namespace to avoid fetched/local namespace collisions) are pinned in a dedicated root **`third_party/`** directory governed by `third_party/manifest.toml` (upstream URL, tag, commit, content hash, member paths, and required notice files)—avoiding `vendor/` (native archives) and `packages/` (engine `VERSION` checks).
  - `sausage sync` and `closure.blood` resolve transitive dependencies across `packages/` and `third_party/`; `tools/lib/package.ts` includes `third_party/` (and pre-bundled web runtime + `rendezvous.ts`) in releases while excluding `third_party/` from `release.ts`'s engine-version check; `cook` and `gpu_bgpu` share one `bnaga` from `third_party/bgpu`.
  - Each wrapper package commits upstream `LICENSE` and `THIRD-PARTY-NOTICES.md` in its own `licenses/` directory; `licenses.blood` treats a wrapper's `licenses/` as covering its pinned `third_party/` or fetched sub-package and fails with `build.missing_license` if any `third_party/` source lacks a notice.

### 2. Step-driven browser loop, non-JSPI presentation, and late GPU errors

Browser targets await all asynchronous initialization before entering WebAssembly (WebGPU adapter/device, WASM module, required pack closure, IndexedDB preload), then drive the game without JSPI:

```text
sausage_start() -> handle         once
sausage_frame(handle, now_ms)     from requestAnimationFrame (ticks + draws)
sausage_tick(handle, now_ms)      from hidden-tab worker timer (ticks only, no draw)
sausage_stop(handle)              on pagehide / teardown
```

- **Non-suspending WebGPU presentation:** `gpu_bgpu` on `wasm32` must **not** call `bgpu-hal/web`'s suspending `Js.next_frame()`. Instead, `web_host` acquires the canvas texture, runs `sausage_frame`, submits the command buffer, and returns synchronously to `requestAnimationFrame`, retiring released GPU resources without blocking.
- **`Gpu.read_texture`** returns `0` with `gpu.cannot_wait` on `wasm32` (on native, `read_texture` remains fully supported for `fights.blood`, `runner/pictures.blood`, editor screenshots, and `--smoke`).
- **`Gpu.pipeline_state`** with `wait` reports `Made` once queued on `wasm32`; boot performs one warm-up draw per pipeline to avoid first-frame stalls.
- **Late WebGPU errors & device loss:** Asynchronous WebGPU validation errors are **never** stuffed into destructive `Gpu.failure()` (which `gpu.Device` only reads after a synchronous refusal). Instead, `gpu_bgpu` maintains a bounded per-frame drained queue of late errors tagged with the offending resource label (surfaced in `web_host.Stats` and `Session.take_async_errors()`), and reports WebGPU device loss through `ScreenSize.failed` (which [renderer.blood](../../packages/render/src/renderer.blood) already handles).

### 3. Graphics, desktop windowing, and WGSL shaders

- **`packages/gpu_bgpu`** (Ring 2, Optional): implements `platform.Gpu` over `bgpu` on native desktop (Vulkan, Direct3D 12, Metal) and browser WebGPU, supporting **both** windowed surfaces (taking any `bgpu_core.WindowHandle` with zero dependency on `sdl3`, `window_bgpu`, or `web_host`) **and** headless offscreen rendering with native `read_texture` (`render_proof`, `--smoke`, `runner/pictures.blood`). Exposes `gpu_bgpu.Stats` as text/JSON. Slice 2 measures warmed non-empty `submit`+`present` allocations through `bgpu` (eliminating per-submit scratch `Vec` allocations in `bgpu`'s Vulkan queue so `@budget(max_heap_allocs: 0)` holds end-to-end).
- **`packages/desktop_io`** (Ring 1, Optional, native): host-neutral desktop `StartArgs`, OS storage directory discovery, second-copy file locking, atomic pure-Blood `SaveStore`, `OptionStore`, and threaded `AssetLoader` over `std.sys.Fs` / `std.sync`, monotonic clock/sleep helpers, and OS error dialog fallback—shared by `window_bgpu` and usable without `sdl3`.
- **`packages/window_bgpu`** (Ring 2, Optional, native): wraps `bgpu-window` behind `platform.Window`, `platform.Input`, and `platform.Host` (plus headless mode for `--smoke`). In Slice 2b we extend the vendored `bgpu-window` (and upstream patches) with **physical USB HID scancodes**, separate left/right modifiers, **focus-loss events** (clearing held keys on Alt+Tab), basic text input events, function keys (`F1`–`F12` for the dev deck), and bounded `poll_after` accumulation. Desktop gamepads, haptics, IME, locked-relative mouse, and multi-display exclusive fullscreen return honest empty/refused diagnostics pointing to optional `sdl3` window-only (or a future standalone pure-Blood window+gamepad library).
- **Optional `sdl3` window-only seam:** adds `sdl3.Session.open_window_only(title, width, height, resizable)` (creating `SDL_Window` + input/pads/haptics/events without `SDL_GPUDevice`), a native handle accessor returning the exact handle `bgpu` expects (Win32 `HWND`/`HINSTANCE`, Xlib, Wayland, and macOS **`NSView`** from `NSWindow.contentView`—not `CAMetalLayer`), and decouples `present_mode`/resize from `w->gpu` in [window.c](../../packages/sdl3/csrc/window.c).
- **Shaders (`SGS3` / `SGS2`), `GpuCaps`, and per-target stripping:**
  - Add `ShaderFormat.Wgsl` and `GpuDriver.WebGpu` at the end of their enums, and add `shader_format: ShaderFormat` to `platform.GpuCaps` (updating [gpu.h](../../packages/sdl3/csrc/gpu.h), [gpu.c](../../packages/sdl3/csrc/gpu.c), and layout size checks in [session_tests.blood](../../packages/sdl3/src/session_tests.blood)) so `gpu_bgpu` reports its real underlying API (`Vulkan`/`Metal`/`Direct3d12`/`WebGpu`) while requesting `.Wgsl`.
  - Keep `SGS1` exclusively for lone legacy SPIR-V payloads. Introduce **`SGS3`** (or an explicit metadata-flags word in a bumped cooked-shader version) carrying the cooked `discards` bit and typed format table even when only a single `Wgsl` payload remains, while preserving full backward-compatible reading and SPIR-V discard scanning for existing `SGS1`/`SGS2` files. Update [shader_targets.blood](../../packages/cook/src/shader_targets.blood) cooking keys and [tools/build_shaders.ts](../../tools/build_shaders.ts).
  - Change `cook.Formats` to explicit flags `{ spirv, msl, dxil, wgsl }`. Include `wgsl` in `usual_formats()` (measuring the size delta in Slice 2a) and regenerate [shaders_gen.blood](../../packages/render/src/shaders_gen.blood) with WGSL so default cooked packs and mods work on both `sdl3` and `gpu_bgpu` games.
  - `sausage build --target <name>` strips formats according to that target's GPU ingredient (`gpu_bgpu` → `wgsl` only; `sdl3` → OS formats), honoring explicit `[shaders] formats` and ADR 0110's optional-pack rule, and isolating/serializing per-target generated `shaders_gen.blood` / `own_build.blood` overlays so alternating builds never clobber each other.
- **Uniforms, formats, mipmaps, PNGs:** per-frame uniform ring buffer with 256-byte dynamic offsets; WebGPU MSAA 1 or 4 via `GpuCaps` (`render` uses `Rgba16Float`, core renderable in WebGPU; `Rg11b10Float` target refused with diagnostic when unsupported); backend-generated mipmaps; pure-Blood PNG decoder for `create_texture_from_png` (plus page preload on web).

### 4. Physics: `packages/box3d` (Ring 1, pure Blood, native & web)

`packages/box3d` wraps `bbox3d` with zero FFI and bit-exact determinism across native and `wasm32`, preserving ADR 0074 Rule E's two-level model:

1. **Direct typed `box3d` API:** exposes `bbox3d`'s full capabilities (all 13 joints, soft-step tuning, wind/water/explosions, character movers, native snapshots, `box3d.WorldView` inspection) without an abstraction ceiling. In `sausage dev`, direct calls cross reload via an optional Rule D host adapter (`box3d_dev`) backed by the single steady-host `box3d.World` (so reloadable game libraries keep `caps: []` despite `bbox3d`'s `caps: [.Scheduler]`, and DVR stays authoritative).
2. **`box3d.Live: platform.Physics` bridge:** implements the batched `platform.Physics` contract with explicit, honest limits:

| `platform.Physics` contract | In `packages/box3d` |
|---|---|
| `Box`, `Sphere`, `Capsule`, `TriangleMesh`, `Heightfield`, compound `parts` | Mapped to `bbox3d` primitives, meshes, terrain, and multi-shape bodies |
| `ConvexHull` | `bbox3d` caps hulls at **128 vertices, faces, and edges** (vs. Jolt's 1024) and has no separate `convex_radius` padding; inputs exceeding 128 fail loudly with `physics.hull_too_large` (and `convex_radius` behavior is documented and tested in `physics_contract`) |
| `Dynamic`, `Fixed`, `Kinematic`, `Upright`, `swept` CCD, sensors, `layer`/`mask`/`group`/`set_pairs`, `cast`, `overlap_sphere` | Mapped to `bbox3d` bodies, fixed-rotation dynamic, CCD, sensors, `should_collide` + negative groups, and queries |
| `Fixed`, `Hinge` | Mapped to `bbox3d` weld and revolute joints + motor drives |
| `SwingTwist` | Coordinate-converted from Sausage X-twist to `bbox3d` Z-twist. **Supported subset:** equal Y/Z cone angle ≤ π/2 (with documented spring/motor conversion). Unequal Y/Z swing limits or angles > π/2 (such as `human`'s 1.85/2.15 rad shoulders) are **refused loudly** with `physics.unsupported_joint_limits` |
| `SixDof` | **Unsupported.** Refused with `physics.unsupported_joint` |
| Preflight & atomic rollback | `sausage check` / `cook` refuses `SixDof` and out-of-range `SwingTwist` rigs for targets reaching `box3d` (and updates [rig/src/check.blood](../../packages/rig/src/check.blood)'s advice). At runtime, [rig/src/doll.blood](../../packages/rig/src/doll.blood) and callers roll back partially created rigs on joint refusal rather than returning disconnected bodies |
| `capture_contacts`, `clear()`, snapshots | Sorted contacts with solver impulses; `clear()` retains colliders and resets to bit-identical fresh state; snapshots bundle `bbox3d`'s `World.save_state` + retained `GeometryTable` + last-step contacts/overlaps (supporting both light in-host and self-contained whole snapshots for DVR) |

`physics_contract.check_world` runs on both `jolt` and `box3d`, covering mixed valid/invalid batches, collider retention across `clear()`, stale IDs, teleport contact invalidation, sensor filtering, snapshot restore, `human` chest/shoulder rigs, and `@budget(max_heap_allocs: 0)` per step.

### 5. Audio: `packages/audio_baudio` (Ring 1) + native/web sinks (Ring 2)

- **`packages/audio_baudio`** (Ring 1, zero FFI): wraps `baudio`'s pure-Blood mixer and WAV/Ogg Vorbis decoders behind `platform.Audio` (plus direct `baudio` API and `audio_baudio.MixerView` inspection). Because upstream `baudio` buses only have volume/fade/pause, Slice 3 implements Sausage's `BusRackDesc` DSP chain ([rack.blood](../../packages/platform/src/rack.blood), including lowpass used by the default template's `paused.mix.toml`) in pure Ring 1 Blood over `audio_baudio`'s bus block buffers—proving parity against `paused.mix.toml` and Ragball's mix.
- **`packages/audio_baudio_native`** (Ring 2, native): spawns a dedicated audio output thread pumping `audio_baudio` into a bounded ring buffer (target 10–20 ms latency) over WASAPI (Windows), Core Audio (macOS), or dynamically loaded (`dlopen`) ALSA/PulseAudio on Linux (requiring **no** `libasound2-dev`/`libpulse-dev` at compile time, emitting a clear diagnostic if no runtime audio library is present, and cleanly recovering on device disconnect).
- **`packages/audio_baudio_web`** (Ring 2, `wasm32`): runs the authoritative `audio_baudio` mixer inside the **main WASM module** (preserving 100% synchronous `platform.Audio` semantics—dynamic `load_sound`, `seconds()`, Ogg/PCM streaming, `stream_room()`, `mix_frame()`, and bus DSP) and streams mixed stereo float PCM blocks to a minimal bounded-queue AudioWorklet processor via `MessagePort` (no `SharedArrayBuffer`), starting on the first user click/key gesture.

### 6. Browser host & multiplayer: `packages/web_host` and `packages/net_web`

#### `packages/web_host` (Ring 2, Optional, `wasm32-unknown-unknown`)
- **No WASM threads / no COOP+COEP headers** (requires a [secure context](https://developer.mozilla.org/en-US/docs/Web/API/WebGPU_API): `https://` or `localhost`).
- **Input:** physical scancodes, mouse + Pointer Lock, touch as pointer, and controllers via the browser Gamepad API (`key_label` empty when unavailable).
- **Assets (`packages/assets` on web):** decouples `packages/assets`'s pack catalog/VFS reader from `std.sys.Fs`/`std.sys.Process` so `web_host` feeds preloaded pack bytes (the full required pack + patch closure, or a validated self-contained bootstrap pack) and on-demand fetched optional packs directly into the existing VFS/catalog validation (never overloading `AssetLoader` with pack mounting).
- **Saves, options, and multi-tab ownership:** preloads IndexedDB saves and options before `sausage_start`, writes asynchronously behind with atomic replacement and backup recovery, tracks asynchronous option-save completion/failure (extending `OptionStore` or routing option writes through `SaveStore`'s queued status path), and guards multi-tab writes via the Web Locks API / BroadcastChannel. Games should still offer save export against browser eviction.
- **Randomness:** implements `std.sys.Random` over Web Crypto (`crypto.getRandomValues`) so `netcode.Host.hear` tickets work in browsers.
- **Page script:** dependency-free TypeScript **pre-bundled into the Sausage distribution** (game authors do not need `bun` installed).
- **Observability:** `web_host.Stats` (frame time, WASM memory, drained late GPU errors, adapter info, bytes loaded) exposed as text/JSON and via `sausage.stats()`.

#### `packages/net_web` (Ring 2, Optional, `wasm32-unknown-unknown`)
- **Same `platform.Net`, `Sockets`, and `Online` services:** two WebRTC data channels per peer (reliable+ordered; unordered with `maxRetransmits: 0`) with bounded send/receive queues and framing matching `steam.Relay` to preserve channels and interleaved reliable/sequenced-unreliable delivery. `netlab.check_transport` is refactored into a **resumable state-machine driver** usable by both synchronous native tests and async two-tab browser runs.
- **Meeting & security (all limits land in Slice 7 with the server):** rooms map to `platform.Online` lobbies (`?room=K7QF2M` → `JoinRequested`; `Sockets.host` listens; `connect("room:K7QF2M", 0, channels)` joins). `tools/rendezvous.ts` (Bun TypeScript, shipped with releases) enforces per-IP rate limits, failed-join brute-force limits, origin checks, room/member/payload caps, room ownership + TTL, and zero disk state. Peer ICE candidates are exchanged **only after the host accepts** a join; TURN uses **short-lived credentials minted by the rendezvous server** from an operator secret (never static credentials in public JS), and `relay_only` enforces `iceTransportPolicy: "relay"`, failing with `net.no_route` if no relay is configured or reachable.
- **Hidden host tab & page lifecycle:** while hidden, the hosting page drives `sausage_tick(handle, now_ms)` from a Web Worker timer (avoiding `FixedStep`'s 4-tick-per-call starvation at 1 Hz). Because browsers can still freeze or discard background pages, guests detect host absence via their own silence timer (as `netcode.Guest` already does) and surface "host away" + clean resync/recovery on return.

### 7. Split `packages/runner` and native `sausage dev` on every backend

`sausage dev` stays native (no hot-reload in browsers) and runs every game on its real native-capable ingredients:

- **Split `packages/runner` into `runner_core` + backend host entries:**
  - `packages/runner_core`: backend-agnostic dev loop, DVR, tape, deck, editor IPC, `fights`, `pictures`, and pure-Blood virtual pads—zero dependency on `sdl3`, `jolt`, or `audio`.
  - Backend host contract covers **all** runner interactions: window/input/keys/text/cursors/virtual-pads, GPU headless+windowed readback (`pictures.blood`, video, editor), audio mixing + source-key retention + replay fingerprint (`tape.blood`), physics light/whole/restored snapshots + retained geometry (`outside.blood`), perf gauges, and optional Rule D direct-API adapters (e.g. `box3d_dev`).
  - Stock host entries serve common presets with zero codegen; custom/mixed targets generate `.sausage/dev/host` wiring **only** the selected target's backends, archive checks, and `provide` list. A pure-Blood game runs `sausage dev` with **zero `libSDL3.a`, zero `libJolt.a`, and zero `stb_vorbis`** (note: the dev hot-reload bridge in `runner_core`/`host`/`guest` retains its small internal C ABI shims; shipped pure-Blood games compile zero C).
- **Backend identity in DVR checkpoints & takes:** checkpoints and recorded takes carry a versioned backend identity tag (physics + audio backend IDs). Legacy Jolt takes stay readable; mismatched backends fail cleanly with a diagnostic before mutating live state.
- **No silent mismatch before Slice 4:** until Slice 4 lands, `sausage dev` refuses targets whose backends the current runner cannot host rather than silently running Jolt under a `box3d` game.

### Budgets

Verified as acceptance proofs (for Slice 5's browser example, re-checked after Slices 6–7 with audio + netcode, and Slice 9's native pure-Blood proofs):

- Browser code at most 3 MB gzipped (checked at Slice 5 and again with audio + netcode at Slice 7); first pack at most 7 MB.
- At most 512 MB WebAssembly linear memory.
- Browser: 60 FPS at 1280x720 on an integrated-GPU laptop in Chrome.
- Native: `gpu_bgpu + box3d + audio_baudio` frame time within 1.25x of `sdl-jolt` on the same benchmark scene.
- `@budget(max_heap_allocs: 0)` in steady ticks on `box3d`, `gpu_bgpu` (warmed submit+present), and `audio_baudio`, verified natively.

## Rollout

| Slice | Scope / files | Needs | Acceptance proof | State |
| --- | --- | --- | --- | --- |
| 1 | `packages/box3d` (direct API + `platform.Physics` + `WorldView` + `licenses/`), `rig`/`cook` `SixDof`/limit preflight & rollback, expanded `physics_contract` | — | `physics_contract` passes on Jolt and `box3d` (mixed batches, `clear()` collider retention, teleports, sensors, `human` chest/shoulder limit refusals, snapshots); 512 boxes + joints + meshes + hulls + restored snapshots match bit-for-bit native vs. `wasm32`; `@budget(max_heap_allocs: 0)` per step; shipped `licenses/` includes `bbox3d` | planned |
| 2a | `third_party/` vendor manifest + `sync`/`closure`/`package.ts`/`licenses.blood` support, `packages/gpu_bgpu` (headless + windowed via `WindowHandle`), `SGS3` `discards` flag, `GpuCaps.shader_format`, explicit `cook.Formats` + WGSL in `usual_formats()` & `shaders_gen.blood`, per-target shader stripping | — | Clean Blood workspace resolution & installed-release pack/sync check; `render_proof` headless matches `SDL_GPU` within 2/255 with side-by-side frame times & warmed `@budget(max_heap_allocs: 0)` submit; alternating `sdl3` + `gpu_bgpu` + custom surface + optional pack builds from one workspace; WGSL-only depth-prepass discard test; shipped `licenses/` includes `bgpu` | planned |
| 2b | `packages/desktop_io` (host-neutral `StartArgs`, storage, locks, pure-Blood `SaveStore`/`OptionStore`/`AssetLoader`, clocks), `packages/window_bgpu` (extended with physical scancodes, L/R modifiers, focus loss, text events, F-keys, `poll_after`, headless mode), optional `sdl3.Session.open_window_only` (`NSView` on macOS + decoupled `present_mode`) | 2a | Windowed + headless `window_bgpu + gpu_bgpu` (zero C archives) and mixed `sdl3 + gpu_bgpu` render, resize, save/reload, and pass AZERTY/both-Shifts/Alt+Tab/text/F-key input tests | planned |
| 3 | `packages/audio_baudio` (Ring 1 mixer + pure-Blood `BusRackDesc` DSP + `licenses/`), `packages/audio_baudio_native` (Ring 2 output thread + `dlopen` ALSA/PulseAudio, WASAPI, Core Audio) | 2a (`third_party/`) | Mix matches native `audio.Mixer` oracle on `paused.mix.toml` (lowpass) and Ragball's mix; native playback + disconnect recovery + offline render pass with zero SDL3 audio, `stb_vorbis`, or Linux `-dev` audio packages linked; `@budget(max_heap_allocs: 0)` steady mix; shipped `licenses/` includes `baudio` | planned |
| 4 | Split `packages/runner` into `runner_core` + pluggable host entries & `.sausage/dev/host`, `box3d_dev` Rule D adapter, versioned checkpoint/take backend tags, per-target `sausage check`/`build`/`dev` resolution (native targets) | 1, 2b, 3 | `dev_proof` hot-reload, DVR scrub/rewind (after mesh & audio reload), fresh-process tape replay, direct `box3d`-only joint across reload/rollback, and screenshot/editor capture pass on pure-Blood (`window_bgpu + gpu_bgpu + box3d + audio_baudio_native`, zero C archives) and on `sdl-jolt`; mismatched takes refused cleanly | planned |
| 5 | `packages/web_host` (non-JSPI visible canvas, late-error queue, device loss, Gamepad/Pointer Lock, Web Crypto `Random`), `packages/assets` memory-backed VFS, `sausage build/run --target web` (`--web`), `examples/sandbox_web` | 1, 2a, 4 | Visible canvas with JSPI disabled, resize, shutdown, pipeline rejection, and device loss pass on real GPUs in **Chrome and at least one of Firefox or Safari**; size/memory/FPS budgets met. **Browser Go / Stop gate** | planned |
| 6 | `packages/audio_baudio_web` (main-WASM mixer + Worklet PCM sink); IndexedDB `SaveStore` + async `OptionStore` + multi-tab locks + on-demand optional packs in `web_host` | 3, 5 | Browser mix matches native mix (dynamic load, pre-gesture play, stream exhaustion, suspend recovery); save/options survive tab close after `Ok`; quota refusal, concurrent tabs, backup recovery, and corrupt pack tests pass; browser size re-verified ≤ 3 MB gzipped | planned |
| 7 | `packages/net_web` (WebRTC), resumable `netlab.check_transport`, `tools/rendezvous.ts` with full abuse/origin/rate limits, TURN short-lived credentials, `relay_only`, `sausage_tick` hidden-tab worker | 5 | Resumable `netlab.check_transport` passes between two tabs; `sandbox_netcode` runs 1 browser host + 7 guests; hidden host tab ≥ 99% ticks on time over 10 min + freeze/discard guest recovery; blocked P2P connects via relay; malformed/flood/brute-force joins refused; full browser bundle re-verified ≤ 3 MB gzipped | planned |
| 8 | Multi-preset scaffolding (`sausage new --preset blood\|sdl-jolt` + `--web` wiring), per-preset spine tests (`examples/fireflies` + pure-Blood reference), `tools/lib/verify.ts`, guide text | 4, 5, 6, 7 *(native presets need only 4; full `--web` scaffold needs 5–7)* | Generated games play, save, restart, quit, and pass `--smoke` under each native preset (and `--web` on browsers) in both a clean checkout and a freshly installed release without `build_deps.ts` | planned |
| 9 | Flip `sausage new` default preset to pure-Blood (`blood`: `desktop_io + window_bgpu + gpu_bgpu + box3d + audio_baudio + audio_baudio_native`); keep `sdl-jolt` / `console`, optional `sdl3` window-only, and `games/ragball` green | 8, user sign-off | Clean-machine Linux/macOS/Windows `sausage new` + `dev` + `build` + `run` with zero `build_deps.ts`; native frame-time & all browser budgets met; `games/ragball` + `compat/checks.toml` all green | planned |
| 10 | WebTransport cross-play (browser ↔ dedicated native host), `wasm32-emscripten` (`sdl3` + `jolt` via `emsdk`), and/or a standalone full pure-Blood desktop window/gamepad/haptics/IME library | 5, 7 | To be specified when a game or standalone project asks for it | undecided |

Slices 1, 2a, and 3 are independent, immediately valuable on native desktop, and can be built in parallel (2b follows 2a; Slice 4 brings all native pure-Blood ingredients into `sausage dev` before browser work begins). The merger adds a browser platform to `compat/checks.toml` with Slice 5.

## Alternatives considered

- **A single walled-off "web stack" separate from native:** Forces games to develop on Jolt/`SDL_GPU` and ship on `bbox3d`/`bgpu`, blocks native mix-and-match, and makes future `emsdk` support awkward.
- **Automatic universal physics abstraction hiding Jolt vs. `bbox3d` differences:** Violates ADR 0074 Rule E—either silently drops features (`SixDof`, uneven `SwingTwist`, solver tuning) or traps games behind a lowest-common-denominator ceiling. Two-level honest APIs + preflight checks avoid that wall.
- **`sdl3` window-only as the default desktop window ingredient for `blood`:** Gives desktop gamepads, haptics, IME, and cursor lock immediately, but forces every default `sausage new` project to build/link `libSDL3.a`. Defaulting `blood` to `window_bgpu` + `desktop_io` gives a genuine zero-C-archive pure-Blood stack out of the box, while keeping `sdl3` window-only one dependency swap away until a standalone pure-Blood desktop window+gamepad library exists.
- **Running `audio_baudio` inside the AudioWorklet as authoritative mixer:** Breaks `platform.Audio`'s synchronous IDs, `seconds()`, Ogg/PCM streaming, and `stream_room()` without redesigning the service; keeping the mixer in main WASM and using the Worklet as a thin PCM ring sink preserves full parity with no `SharedArrayBuffer`.
- **Flipping `sausage new` to pure-Blood on day 1:** Premature while `bgpu`, `bbox3d`, and `baudio` are days old. Gating Slice 9 on full proofs and user sign-off protects existing games (`games/ragball`).
- **`SDL_GPU` WebGPU + Jolt via Emscripten first:** Experimental/unreleased in SDL3, requires Asyncify and Emscripten C++, and delivers none of the pure-Blood desktop benefits. Remains possible in Slice 10.
- **Direct browser WebGPU bindings without `bgpu`:** Saves most of `bgpu`'s ~1.5 MB gzipped footprint, but loses native `gpu_bgpu` parity. Remains the fallback if Slice 5 misses the size budget.
- **WebSockets or pixel streaming for browser play:** WebSockets suffer head-of-line blocking and require a central traffic server; pixel streaming costs a GPU per player.

## Limits & risks

- **Pre-mortem — upstream libraries stall or churn:** One author wrote `bgpu`, `bbox3d`, and `baudio` within days. *Mitigation:* pinned `third_party/` + lock hashes, thin wrapper packages, MIT licenses allowing forks, and native Slices 1–4 proven before browser investment.
- **Pre-mortem — `third_party/` vendoring friction:** Keeping `bgpu` and `baudio` under `third_party/` adds staging/release code compared to `.Git` deps. *Mitigation:* one `third_party/manifest.toml` verified by `sync`, `licenses.blood`, and `release.ts`, removable if Blood later allows audited `std.Unsafe` on `.Git` deps.
- **Pre-mortem — Chrome-only WebGPU reach or JSPI leak in `bgpu`:** If `bgpu`'s web surface resists non-suspending presentation or breaks on Firefox and Safari, browser reach collapses. *Mitigation:* Slice 5 tests visible canvas presentation without JSPI on Chrome + Firefox + Safari before Slices 6–7 begin.
- **Pre-mortem — two-physics divergence in dual-target games:** A game keeping `jolt` on desktop and `box3d` on web will differ in ragdolls and joint limits (`SixDof`, uneven `SwingTwist`, 128-vertex hulls). *Mitigation:* the pure-Blood preset uses `box3d` on both desktop and web; dual-stack games use explicit target packages and compile-time replacements rather than hidden emulation.
- **Pre-mortem — strict NATs or abusive peers on WebRTC:** Strict NATs block direct P2P and public rooms invite brute-force/flooding. *Mitigation:* Slice 7 ships all rate/origin/brute-force limits with `tools/rendezvous.ts`, defers IP exchange until host acceptance, mints short-lived TURN credentials server-side, and emits `net.no_route` when relay-only cannot connect.
- **Performance:** Single-threaded WASM physics ran ~3.7x slower than native in the trial; heavy active-ragdoll scenes like Ragball are not promised in browsers.
- **Not in this ADR:** phones, WebGL2, WASM threads (`SharedArrayBuffer`), browser voice comms, browser mods, Steam on web, desktop gamepads/IME under `window_bgpu` (opt into `sdl3` window-only today), and browser ↔ native cross-play (Slice 10, `undecided`).
- **Security:** Browser targets require a secure context (`https://` or `localhost`) and `wasm-unsafe-eval` under CSP. `tools/rendezvous.ts` is the only new internet-facing listener.

## As built *(departures, measurements and surprises only; seed `### Slice N` on acceptance)*
