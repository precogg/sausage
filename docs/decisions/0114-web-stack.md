# ADR 0114: Composable Backend Ingredients, Pure-Blood Default Preset, and Browser Targets

- **Date:** 2026-12-28
- **Status:** Proposed
- **Builds on:** [ADR 0001](0001-three-ring-workspace-and-dependencies.md), [ADR 0035](0035-wgsl-shaders.md), [ADR 0062](0062-netlab-chaos-and-multi-peer-harness.md), [ADR 0068](0068-steamworks-shim.md), [ADR 0074](0074-core-and-optional-modules.md), [ADR 0079](0079-netcode.md), [ADR 0110](0110-metal-shaders-by-default.md)
- **Amends:** [ADR 0074](0074-core-and-optional-modules.md) (on acceptance): updates the package taxonomy (`physics_box3d` and `box3d` over the C library become Ring 1 `box3d` over `bbox3d`; adds `window_bgpu`, `gpu_bgpu`, `baudio`, `web`, and `net_web`), generalizes Rule D's `.sausage/dev/host` from additive modules to pluggable core backends, and reaffirms Rule E (honest interfaces over leaky universal abstractions)

## Open questions

1. **Name for the C/C++ native preset (`sdl3` `SDL_GPU` + `jolt` + `audio`)?** Once proven (Slice 9), the pure-Blood preset (`window_bgpu` + `gpu_bgpu` + `box3d` + `baudio` on desktop—zero C/C++ archives—and `web` + `gpu_bgpu` + `box3d` + `baudio` + `net_web` in the browser) becomes the default for `sausage new`. Games needing full desktop gamepads/haptics/IME today can swap in optional `sdl3` (window-only), and games targeting consoles or tuned specifically for Jolt active ragdolls (such as `games/ragball`) use the C/C++ preset or custom wiring. *(Recommended: `console` or `sdl-jolt`—pick one name before Slice 8.)*
2. **Step-driven frame loop instead of JSPI?** `bgpu`'s own web demo pauses WebAssembly to wait on the browser via JSPI, which [caniuse](https://caniuse.com/wf-wasm-jspi) lists for Chrome and Edge only. If the host awaits everything before start and then calls `frame(now_ms)` per frame, JSPI is not needed—and the same stepper also avoids Asyncify if `sdl3`/`jolt` ever run under Emscripten, while native `main` drives it in a 5-line `while` loop. *(Recommended: yes. It worked in a trial, see [Evidence](#evidence).)*
3. **Browser play over WebRTC first, WebTransport later?** WebRTC lets one player's tab be the host, matching our existing netcode (ADR 0079). WebTransport needs a dedicated server, which no Sausage game has yet. *(Recommended: WebRTC first; WebTransport stays `undecided` until a game wants dedicated servers.)*
4. **Who runs the rendezvous and relay servers?** Two browsers need a small server to find each other, and some pairs of networks need a TURN relay carrying traffic. *(Recommended: Sausage ships `tools/rendezvous.ts` for each game to run, and takes relay address and credentials from the game. We host neither.)*
5. **Gate browser-only slices after Slice 4, and the default-preset flip after Slice 8?** `bgpu`, `bbox3d`, and `baudio` are days old. Slices 1–3 pay off immediately on desktop regardless of the browser. *(Recommended: yes. Browser-only slices 5–7 proceed only if Slice 4 passes across browsers, and flipping `sausage new`'s default preset in Slice 9 requires explicit user sign-off on Slice 8's native + web proofs and benchmarks.)*

## Context

Sausage currently ships desktop games through `SDL_GPU` ([gpu.c](../../packages/sdl3/csrc/gpu.c)), C++ `JoltPhysics` ([packages/jolt](../../packages/jolt/package.blood)), `SDL_AudioStream` + `stb_vorbis` ([packages/audio](../../packages/audio/package.blood)), and ENet ([packages/net](../../packages/net/package.blood)). None of those reaches `wasm32-unknown-unknown` directly:

- **`SDL_GPU`:** we vendor SDL 3.4.23 (Vulkan, Direct3D 12, Metal). An [experimental WebGPU backend](https://github.com/libsdl-org/SDL/pull/16020) was merged on 2026-11-28 for a later release; its author lists busy waiting, a leak, and missing thread safety, and it [requires Asyncify](https://github.com/libsdl-org/SDL/pull/16853).
- **Jolt and our C shims** require a libc, which Blood's `wasm32-unknown-unknown` target does not have (and Emscripten is not a Sausage target yet).
- **ENet** requires UDP sockets, which a browser page cannot open.

Three pure-Blood libraries now cover graphics, physics, and audio across **both native desktops and browsers**:

- **[bgpu](https://github.com/Joseluk/bgpu)** (by the author of `bnaga`): a Blood port of `wgpu` supporting Vulkan, Direct3D 12, Metal, and OpenGL on desktop plus WebGPU in the browser, alongside `bgpu-window` (minimal Win32/X11/Wayland/AppKit windows with basic keyboard, mouse, scroll, and raw `WindowHandle` export—no gamepads, haptics, cursor lock, fullscreen, or IME yet).
- **[bbox3d](https://github.com/Joseluk/bbox3d)**: a pure-Blood 3D physics engine (zero FFI, bit-exact native vs. WebAssembly) with spheres, capsules, convex hulls, triangle meshes, terrain, compounds, CCD, 13 joint kinds with limits/motors/springs, sensors, casts, and snapshots.
- **[baudio](https://github.com/Joseluk/baudio)**: a pure-Blood audio mixer with zero host capabilities in its core (voices, nested buses, spatial audio, streaming, WAV/Ogg Vorbis/FLAC/MP3 decoders), native OS device adapters (WASAPI, ALSA/PulseAudio, Core Audio), and a browser AudioWorklet bridge.

### Verified codebase constraints

Inspecting the current workspace reveals five concrete constraints that shape this design:

1. **`packages/sdl3` couples windowing and `SDL_GPU`.** [session.blood](../../packages/sdl3/src/session.blood) and [sdl3_shim.c](../../packages/sdl3/csrc/sdl3_shim.c) always create `SDL_GPUDevice` when opening a window (`Session.open_without_gpu` forces headless with no window), and [window.c](../../packages/sdl3/csrc/window.c) routes `Window.set_present_mode` and `Window.state().present_mode` straight into `w->gpu`. Making `sdl3` usable as an optional desktop window/gamepad ingredient alongside `gpu_bgpu` requires decoupling window creation, native surface handle retrieval, and swapchain present mode.
2. **`SaveStore`, `OptionStore`, and `AssetLoader` live inside `packages/sdl3`.** [storage.c](../../packages/sdl3/csrc/storage.c) (mostly raw OS calls already) and [loader.c](../../packages/sdl3/csrc/loader.c) currently supply `sdl3.SaveStore`, `sdl3.OptionFile`, and `sdl3.AssetLoader`. A zero-C pure-Blood desktop build (`window_bgpu`) needs pure-Blood desktop implementations of those three services so games do not have to link `libSDL3.a` just to save files or load `.patty` packs.
3. **`packages/gpu` assumes SPIR-V is always present.** [device.blood](../../packages/gpu/src/device.blood) rejects cooked shaders lacking `.Spirv` in `shader_codes()`, parses SPIR-V opcodes at runtime in `shader_discards()` to protect the depth prepass, and derives `ShaderFormat` solely from `GpuDriver`. Any target shipping WGSL-only shaders (browser or native `gpu_bgpu`) needs a cooked `discards` header flag, relaxed `shader_codes()`, and explicit `GpuCaps.shader_format`.
4. **`packages/runner` hardwires `jolt`, `sdl3`, and `audio`.** [packages/runner/package.blood](../../packages/runner/package.blood) and [packages/runner/src/main.blood](../../packages/runner/src/main.blood) directly own `jolt.World`, `sdl3.Session`, and `audio.Mixer` (calling `stats()` and `save()`/`restore()` for DVR). ADR 0074 Rule D's `sausage_runner_ext` only mounts additive side-tables (`net`, `voice_native`), so swapping core backends in `sausage dev` requires generalizing `.sausage/dev/host` to inject core backend providers too.
5. **Blood 0.0.25 reserves `allow_ffi` and `std.Unsafe` for local workspace members.** Pure-Blood packages (`bnaga`, `bbox3d`, `baudio` core) can be pinned as `.Git` dependencies in `package.lock`, whereas FFI-bearing packages (`bgpu`, `bgpu-window`, and `baudio` native OS audio device adapters) must be pinned under `vendor/` and staged as workspace members by `sausage sync`.

### What other engines do

- **Godot 4** first required threads on the web, and thus cross-origin isolation headers that authors often [cannot set on game portals](https://godotengine.org/article/progress-report-web-export-in-4-3/). Since 4.3 a single-threaded build exists and is [the preferred default](https://docs.godotengine.org/en/stable/tutorials/export/exporting_for_web.html), at the cost of higher audio latency. We adopt: no threads on web.
- **Unity** [notes](https://docs.unity3d.com/Manual/WebGPU-limitations.html) uneven WebGPU device coverage and browser texture-format differences; users frequently report [memory pressure on iOS Safari](https://discussions.unity.com/t/webgl-memory-increment-issue-and-crash-on-ios/894771) causing tab reloads. We adopt: a hard memory budget, and no promise for phones.
- **Bevy** offers WebGL2 and WebGPU and [kept WebGL2 as default](https://bevy.org/news/bevy-webgpu/) for reach. We reject WebGL2: it would add a third shader dialect and a second set of renderer limits.
- **Thin evidence:** the Unity threads are user anecdotes, and the Bevy post is from 2023.

### Evidence

Tried on 2026-12-28 on Linux with Blood 0.0.25, bgpu 0.1.4 (`b8861d3`), and bbox3d 0.2.3 (`324e58d`). Trial code is not in the repository; Slices 1–4 repeat it as permanent tests.

| Question | Result |
|---|---|
| Does our renderer compile to WebAssembly? | Yes, unchanged. `render`, `gpu`, `platform`, and `core` over `gpu.Probe` ran 3 frames in Node with no host imports. 1.8 MB raw, 0.5 MB gzipped |
| Does `bbox3d`? | Yes, with no host imports. 1.1 MB raw, 0.4 MB gzipped |
| Same result as native? | One scene, 512 boxes for 300 steps: the height of the last box has the same 32 bits. No other value was compared |
| How much slower? | That scene took 66–69 ms in Node vs. 17–19 ms native: ~3.7x |
| Does `bgpu` draw without JSPI? | Yes. With `WebAssembly.Suspending` and `promising` deleted, 120 frames of a triangle (one call each) produced zero errors and exact expected pixels. Only adapter and device creation had to be awaited before start |
| How large is `bgpu`? | The triangle is 4.2 MB raw, 1.5 MB gzipped (includes shader validation) |

**Not shown by this:** the triangle ran on a software adapter in headless Chromium into an offscreen texture (headless Chromium loses WebGPU canvas devices even without WebAssembly). No real GPU, no visible canvas, no Firefox, no Safari, no native windowed `bgpu`, and no `baudio` device output were measured yet.

## Decision

### 1. Composable ingredients, honest interfaces, and presets

Browser support is **not** a walled-off second stack. Sausage treats each backend domain as an independent **ingredient** available on every platform where it can run; "stacks" are only **named presets** that scaffold a sensible combination of ingredients into `package.blood`.

| Domain / Service(s) | Ingredient | Runs on | Ring | Tier | Reload / Dev |
|---|---|---|---|---|---|
| Window, Input, Host, Storage, Loader (zero-C desktop) | **`window_bgpu`** (over `bgpu-window` + pure-Blood `std.sys.Fs` storage/loader) | Native | 2 | Optional | Steady dev host (via `.sausage/dev/host`) |
| Window, Input, Haptics, Host, Storage, Loader (full desktop) | `sdl3` (full or window-only) | Native *(future: `emsdk`)* | 2 | Optional | Steady dev host |
| Window, Input, Host, Assets, Storage, Loader (browser) | **`web`** (Canvas, DOM, Web Gamepad API, IndexedDB) | `wasm32-unknown-unknown` | 2 | Optional | Browser build only (dev runs natively) |
| `Gpu` | **`gpu_bgpu`** (over `bgpu`, window-library-agnostic) | Native **and** `wasm32-unknown-unknown` | 2 | Optional | Steady dev host (via `.sausage/dev/host`) |
| `Gpu` | `sdl3` (`SDL_GPU`) | Native *(future: `emsdk`)* | 2 | Optional | Steady dev host |
| Physics (`box3d` API + `platform.Physics`) | **`box3d`** (over `bbox3d`) | Native, `wasm32-unknown-unknown`, `emsdk` | 1 (zero FFI) | Optional | Steady dev host *or* direct in game code |
| Physics (`jolt` + `platform.Physics`) | `jolt` | Native *(future: `emsdk`)* | 2 | Optional | Steady dev host |
| Audio (`baudio` API + `platform.Audio`) | **`baudio`** (core + native/web sinks) | Native, offline, `wasm32-unknown-unknown` | 1 core / 2 sinks | Optional | Steady dev host (native sink) |
| Audio (`platform.Audio`) | `audio` (`SDL_AudioStream` + `stb_vorbis`) | Native *(future: `emsdk`)* | 2 | Optional | Steady dev host |
| `Net`, `Sockets`, `Online` | `net`, `steam` | Native | 2 | Optional | Rule D (`net_dev`) |
| `Net`, `Sockets`, `Online` | **`net_web`** (WebRTC + rendezvous) | `wasm32-unknown-unknown` | 2 | Optional | Browser build / multi-tab tests |

#### Honest interfaces (reaffirming ADR 0074 Rule E)

We make it **possible** to mix ingredients and to maintain one game across multiple targets—we do **not** try to make every swap automatic behind a lowest-common-denominator wall where games get stuck:

- **Shared Ring 1 services where contracts genuinely fit:** `platform.Gpu`, `platform.Audio`, `platform.Net`/`Sockets`/`Online`, `platform.Window`/`Input`/`Host`, and `platform.Physics` for cross-cutting engine kits (`camera`, `scene_physics`, standard rigid-body play). Unsupported operations fail loudly with a structured `core.Diagnostic`—never silently.
- **Direct access to each ingredient's own API:** Every backend keeps its own typed API and escape hatches (especially `box3d` vs. `jolt`, where solver, joint, and motor semantics genuinely differ). A game targeting two stacks uses separate target packages (e.g. `app/` and `web/`) and compile-time/module replacements wherever physics or platform behavior diverges, rather than being forced through a leaky universal wrapper.
- **Every ingredient runs everywhere it can:** `window_bgpu`, `box3d`, `gpu_bgpu`, and `baudio` are first-class on native Linux, macOS, and Windows—not browser-only fallbacks. Likewise, nothing in the manifest or checker precludes compiling `sdl3`, `jolt`, or `audio` via `emsdk` on a future `wasm32-emscripten` target.

#### Presets and the pure-Blood default

Presets are scaffolding choices for `sausage new --preset <name>` (and adding targets), never a compiler switch that can disagree with `package.blood` (ADR 0074 Rule C):

- **Pure-Blood preset (`blood`, target default once Slice 9 passes):**
  - Desktop (`app/`): `window_bgpu` + `gpu_bgpu` + `box3d` + `baudio` — **100% pure Blood with zero C/C++ archives** (`build_deps.ts` not needed), so authors immediately feel ownership of their stack. Games needing desktop gamepads, haptics, IME, or 3D cursor lock today can swap `window_bgpu` → optional `sdl3` (window-only) until a full pure-Blood desktop window+gamepad library exists.
  - Browser (`web/`): `web` (including the Web Gamepad API and Pointer Lock) + `gpu_bgpu` + `box3d` + `baudio` + `net_web`.
  - One graphics API (`bgpu` + WGSL), one physics engine (`box3d`, bit-exact desktop ↔ browser), and one audio mixer (`baudio`, pure-Blood WAV/Vorbis) everywhere.
- **C/C++ native preset (`sdl-jolt` / `console`; stays default until Slice 9, opt-in thereafter):**
  - Desktop (`app/`): `sdl3` (`SDL_GPU` + window/gamepads/haptics) + `jolt` + `audio` + `net` (+ optional `steam` / `voice_native`).
  - Intended for console targets and games tuned for Jolt's active-ragdoll solver (such as `games/ragball`).
- **Custom combinations:** Any compatible mix wired in `package.blood` works directly (e.g. `sdl3` window-only + `gpu_bgpu` + `box3d` + `baudio`, `sdl3` + `box3d` + `audio`, `sdl3` window-only + `gpu_bgpu` + `jolt`, or `window_bgpu` + `gpu_bgpu` + `jolt`).

#### Multi-target `sausage.toml` and target-compatibility checks

`[targets] ship = "app"` remains backwards-compatible. Additional targets are declared under `[targets]` with their compilation platform (`native`, `wasm32`, and future `wasm32-emscripten`):

```toml
[targets]
ship = "app"
web = "web"   # shorthand for [targets.web] package = "web", platform = "wasm32"
```

- **`sausage build --target <name>` / `sausage run --target <name>`:** builds and runs any named target (`--web` is shorthand for `--target web`). A `wasm32` target writes a folder of static files (`index.html`, `.wasm`, page script, and `.patty` packs); `run --web` serves it on localhost.
- **`sausage check`:** checks every declared target against per-package target compatibility instead of a hardcoded web-only check. Reaching an incompatible package (e.g. `jolt` from a `wasm32` target, or `web` from a `native` target) fails with `check.target_incompatible`, showing the dependency chain and naming compatible ingredients.
- **Pinning, vendoring, and licenses:** Pure-Blood `bbox3d` and `baudio` core pin in `package.lock` (tag, commit, hash) like `bnaga`. Because Blood 0.0.25 restricts `allow_ffi` / `std.Unsafe` to local workspace members, FFI-bearing `bgpu` and `baudio` native OS device packages are pinned under `vendor/` (by commit/tag) and staged as workspace members by `sausage sync`, keeping `cook` and `gpu_bgpu` on one `bnaga`. Their `LICENSE` and `THIRD-PARTY-NOTICES.md` files flow through ADR 0074's license checks into shipped `licenses/`.

### 2. Step-driven frame loop, and no waiting on the web

Browser targets await all asynchronous setup before starting WebAssembly (WebGPU adapter and device, WASM module, first pack, and IndexedDB preload), then drive the game one frame at a time:

```text
sausage_start() -> handle      once
sausage_frame(handle, now_ms)  from requestAnimationFrame
sausage_stop(handle)           when the page is left
```

The same step-driven structure works on native (called from a small `while` loop) and on future `wasm32-emscripten` (`emscripten_set_main_loop` without Asyncify), letting `app/` and `web/` share almost all host logic. On `wasm32`, `web.Loop` stores loop state in `std.hot` boxes; `bgpu`'s linear `Device` is claimed with `try_box_claim` and returned with `box_put`, as `bgpu-native` does. `core.FixedStep` bounds catch-up ticks per frame.

Operations that would block follow explicit non-blocking contracts on `wasm32`:

- **`Gpu.read_texture`** returns `0`, with `gpu.cannot_wait` from `failure` (only the dev z-fighting check [fights.blood](../../packages/render/src/fights.blood) calls it today).
- **`Gpu.pipeline_state`** with `wait` reports `Made` once submitted to the browser; boot draws once per pipeline to avoid first-frame stalls.
- **Late WebGPU validation errors** are queued and surfaced on the next `failure` call (and in `web.Stats`).

### 3. Graphics & desktop windowing: `packages/gpu_bgpu`, `packages/window_bgpu`, optional `sdl3` window-only, and WGSL cooking

- **`packages/gpu_bgpu`** (Ring 2, Optional): implements `platform.Gpu` over `bgpu` on **both** native desktop (Vulkan, Direct3D 12, Metal, OpenGL) and browser WebGPU, plus `gpu_bgpu.Stats` text/JSON inspection. **It is completely window-library-agnostic:** it accepts a `bgpu_core.WindowHandle` (Win32/Xlib/Wayland/AppKit/Web) plus resize/present-mode calls, with zero dependency on `sdl3`, `window_bgpu`, or `web`.
- **`packages/window_bgpu`** (Ring 2, Optional, native desktop): wraps `bgpu-window` behind `platform.Window`, `platform.Input`, and `platform.Host`, paired with pure-Blood desktop `SaveStore`, `OptionStore`, and `AssetLoader` over `std.sys.Fs` / `std.sync` (decoupled from `packages/sdl3` so zero-C desktop games never need `libSDL3.a`). It gives Win32, X11, Wayland, and AppKit windows with keyboard, mouse, scroll, and resize; features `bgpu-window` lacks today (desktop gamepads, haptics, IME, locked-relative mouse, multi-display exclusive fullscreen) return honest empty/refused diagnostics pointing to optional `sdl3` window-only (or a future standalone pure-Blood window+gamepad library, which drops straight into this slot).
- **Optional `sdl3` window-only seam:** for desktop games that want `gpu_bgpu` + `box3d` + `baudio` **with** SDL3's gamepad DB, haptics, IME, locked-relative mouse, and display management:
  - Add `sdl3.Session.open_window_only(title, width, height, resizable)` (opens `SDL_Window` + input/pads/haptics/events without `SDL_GPUDevice`) and a native window handle accessor (`SDL_GetWindowProperties` → Wayland/X11/HWND/CAMetalLayer) returning the handle `gpu_bgpu` takes.
  - Decouple `present_mode` and resize reconfiguration from `w->gpu` in [packages/sdl3/csrc/window.c](../../packages/sdl3/csrc/window.c) so `gpu_bgpu` owns swapchain presentation cleanly when paired with an SDL3 window.
- **Shaders & `packages/gpu` updates:**
  - Add `ShaderFormat.Wgsl` and `GpuDriver.WebGpu` at the end of their enums (preserving existing integer values), and add `shader_format: ShaderFormat` to `GpuCaps` so `gpu_bgpu` reports its real underlying API (`Vulkan`, `Metal`, `Direct3d12`, or `WebGpu`) while asking `gpu.Device` for `.Wgsl`.
  - Record a `discards` flag bit in the cooked `SGS2` header at cook time so [packages/gpu/src/device.blood](../../packages/gpu/src/device.blood)'s `shader_discards()` no longer requires SPIR-V bytecode at runtime, and relax `shader_codes()` to accept any non-empty set of formats (including WGSL-only).
  - `cook` adds `wgsl` alongside `spirv`, `msl`, and `dxil` (`bnaga` maps `@slot(n)` to `gpu_bgpu`'s binding layout). `sausage build` strips shader formats by the target's GPU ingredient (`gpu_bgpu` → `wgsl` only, whether native or web; `sdl3` → `spirv`/`msl`/`dxil`).
- **Uniforms, formats, mipmaps, PNGs:**
  - `DrawCall` uniform word runs pack into a per-frame ring buffer bound with 256-byte-aligned dynamic offsets.
  - Differences surface through `GpuCaps`: WebGPU allows 1 or 4 MSAA samples; `render` uses `Rgba16Float` ([pipelines.blood](../../packages/render/src/pipelines.blood)), which is core renderable in WebGPU, while `Rg11b10Float` as a render target is optional and refused with a diagnostic if unsupported.
  - Mipmaps are generated by `gpu_bgpu` (WebGPU has no automatic mipmap generation).
  - PNG decoding uses a pure-Blood decoder in `create_texture_from_png` (and page-side preload through `AssetLoader` on web).

### 4. Physics: `packages/box3d` (Ring 1, pure Blood, native & web)

`packages/box3d` wraps `bbox3d` with zero FFI and bit-exact determinism across native and `wasm32`, following ADR 0074 Rule E's two-level design:

1. **Direct typed `box3d` API:** exposes `bbox3d`'s full capabilities (all 13 joint kinds, soft-step/sub-step tuning, wind/water/explosions, character movers, native snapshots, and `box3d.WorldView` text/JSON inspection) so games built on `box3d` never hit a lowest-common-denominator wall.
2. **`box3d.Live: platform.Physics` bridge:** implements the batched `platform.Physics` contract with the same id rules, diagnostics, and `@budget(max_heap_allocs: 0)` steady-state guarantee so cross-cutting kits (`camera`, `scene_physics`, standard rigid bodies) work with either `box3d` or `jolt`.

Mapping of [packages/platform/src/physics.blood](../../packages/platform/src/physics.blood) to `bbox3d` (audited and proven in Slice 1):

| `platform.Physics` contract | In `packages/box3d` |
|---|---|
| Shapes: `Box`, `Sphere`, `Capsule`, `ConvexHull`, `TriangleMesh`, `Heightfield`, compound `parts` | Mapped directly to `bbox3d` primitives, hulls, meshes, terrain, and multi-shape bodies |
| Motion: `Dynamic`, `Fixed`, `Kinematic`, `Upright`, `swept` CCD | Native `bbox3d` dynamic/static/kinematic, fixed-rotation dynamic for `Upright`, `bbox3d` CCD for `swept` |
| Sensors & filtering: `is_sensor`, `capture_overlaps`, `layer`/`mask`, `group`, `set_pairs` | `bbox3d` sensors + contact filter (`should_collide` hook and negative group ids) |
| Queries: `cast` (ray/sphere/box/capsule), `overlap_sphere` | Mapped to `bbox3d` ray/shape casts and overlap queries |
| Joints: `Fixed`, `Hinge`, `SwingTwist` + `drive_joints` motors | Weld, revolute, and spherical (cone/twist limits) with `bbox3d` spring/motor drives |
| `SixDof` joints | **Unsupported.** Refused loudly with `physics.unsupported_joint` (used by [cook/src/rig.blood](../../packages/cook/src/rig.blood) for uneven rig limits and [human/src/traversal.blood](../../packages/human/src/traversal.blood) for climbing grips—games needing Jolt `SixDof` keep `jolt` or replace those joints for `box3d`) |
| `capture_contacts`, `clear()` | Deterministic sorted contacts with solver impulses; `clear()` resets to bit-identical fresh state |
| Snapshots (`save` / `restore`) | `bbox3d` `World.save_state` / `load_state` (own format; incompatible with Jolt snapshots) |

A shared `physics_contract.check_world` suite runs against both `jolt` and `box3d`, checking contract invariants (ids, refusals, sorted contacts, `clear()`, snapshots, zero heap allocations per step)—not identical ragdoll motion. On native, `box3d` supports optional multi-threaded stepping via `Scheduler` while defaulting/supporting single-threaded deterministic stepping for native ↔ web bit parity.

### 5. Audio: `packages/baudio` (pure-Blood mixer on native, offline, and browser)

- **Core (`Ring 1`, zero FFI, zero SDL3 / `stb_vorbis`):** wraps `baudio`'s pure-Blood mixer and pure-Blood WAV / Ogg Vorbis decoders behind `platform.Audio` (plus direct `baudio` API and `baudio.MixerView` inspection). Runs identically offline in tests, on headless servers, on desktop, and in the browser. Any bus rack DSP node that `baudio` does not support is refused loudly with a `core.Diagnostic`, never silently dropped.
- **Output sinks (`Ring 2`):**
  - **Native desktop:** thin OS device adapters from `baudio` (WASAPI on Windows, ALSA/PulseAudio on Linux, Core Audio on macOS)—no SDL3 audio archive required.
  - **Browser:** standalone AudioWorklet WASM module via `baudio`'s web bridge; starts on the first user click/key gesture as browsers require.

### 6. Browser host & multiplayer: `packages/web` and `packages/net_web`

#### `packages/web` (Ring 2, Optional, `wasm32-unknown-unknown`)
- **No threads:** zero `Cross-Origin-Opener-Policy` / `Cross-Origin-Embedder-Policy` headers required, so any static host or game portal works. `effort` and `jobs` run on the single thread.
- **Input:** keyboard by physical scancode, mouse (including Pointer Lock), touch as pointer, and controllers via the browser Gamepad API. `key_label` returns empty where the browser hides layout.
- **Assets:** the first `.patty` pack loads before `sausage_start` behind an HTML progress bar; subsequent packs stream on demand through `AssetLoader`.
- **Saves & options:** preloaded from IndexedDB into memory before start and flushed asynchronously behind; `poll_status` returns `Ok` only after IndexedDB commits. Because browsers/users can evict storage, games should offer save export.
- **Page script:** part of the shipped browser bundle (not a repo script), written in dependency-free TypeScript bundled by `bun`.
- **Observability:** `web.Stats` (frame time, WASM memory, late GPU errors, adapter info, bytes loaded) exposed as text/JSON and via `sausage.stats()` in the browser console.

#### `packages/net_web` (Ring 2, Optional, `wasm32-unknown-unknown`)
- **Same `platform.Net`, `Sockets`, and `Online` services:** each peer opens two WebRTC data channels (one reliable+ordered, one unordered with `maxRetransmits: 0`), with a small framing header matching `steam.Relay` to preserve channels and `send_unreliable` ordering. Must pass `netlab.check_transport`.
- **Meeting:** a room is a `platform.Online` lobby (as in [ADR 0068](0068-steamworks-shim.md)). `create_lobby` requests a room from the rendezvous server; its `u64` id renders as a short code (`K7QF2M`), `?room=K7QF2M` arrives as `JoinRequested`, `Sockets.host` listens in that room, and `connect("room:K7QF2M", 0)` joins. Storefront-only features (friends, presence, public search) return empty or refuse cleanly.
- **Rendezvous server:** `tools/rendezvous.ts` (Bun TypeScript, no external packages), passing only signaling and small lobby metadata—never game traffic—with per-IP room limits, member caps, payload limits, room TTLs, and zero disk state.
- **Trust & privacy:** peer packets are untrusted and run through the same `netcode` validation as ENet; `account_of` is `0`. Peers see each other's IP unless the game sets `relay_only` (requiring TURN).
- **Hidden host tab:** browsers pause `requestAnimationFrame` and [throttle timers](https://developer.chrome.com/blog/timer-throttling-in-chrome-88) to ~1 Hz in background tabs. A hosting page switches ticks to a Web Worker message loop while hidden; Slice 6 measures whether all three browsers keep it unthrottled, falling back to signaling "host is away" to guests if throttled.
- **Browser ↔ native cross-play** (WebTransport to a dedicated native host) and **Emscripten (`sdl3`/`jolt`)** stay `undecided` (Slice 10) until a game asks for them.

### 7. Development (`sausage dev`) with pluggable core backends

`sausage dev` stays native (no hot-reload inside the browser), and **every game develops on its real native-capable ingredients**:

- Decouple `packages/runner`'s dev loop (DVR, tape, hot-reload, deck, editor IPC) from concrete `jolt.World`, `sdl3.Session`, and `audio.Mixer` behind thin host backend hooks (including `stats()` and physics `save()`/`restore()` for DVR checkpoints).
- Generalize `.sausage/dev/host` ([modules.blood](../../packages/cli/src/modules.blood)) so it wires both **core backends** (`Window`/`Input`: `window_bgpu` or `sdl3`; `Gpu`: `gpu_bgpu` or `sdl3.Gpu`; `Physics`: `box3d` or `jolt`; `Audio`: `baudio` or `audio`) and **additive Rule D modules** (`net`, `voice_native`).
- Stock `runner` remains zero-codegen for the default backend set; any custom/mixed target generates `.sausage/dev/host` automatically. A pure-Blood game needs **zero `libSDL3.a`, zero `libJolt.a`, and zero `stb_vorbis`** to run `sausage dev`.
- `sausage dev --target <name>` (e.g. `sausage dev --target web`) runs native hot-reload using that target's cross-platform ingredients (`gpu_bgpu`, `box3d`, `baudio`) inside a native window (`window_bgpu`, or `sdl3` when the workspace includes it).

### Budgets

Verified as acceptance proofs (for Slice 4's browser example and Slice 8/9's native pure-Blood proofs):

- Browser code at most 3 MB gzipped; first pack at most 7 MB.
- At most 512 MB WebAssembly linear memory.
- 60 FPS at 1280x720 on an integrated-GPU laptop in Chrome.
- `@budget(max_heap_allocs: 0)` in steady ticks on `box3d`, `gpu_bgpu`, and `baudio`, verified natively.

## Rollout

| Slice | Scope / files | Needs | Acceptance proof | State |
| --- | --- | --- | --- | --- |
| 1 | `packages/box3d` (direct API + `platform.Physics` + `WorldView`), shared `physics_contract` | — | Full `platform.Physics` capability audit complete; `physics_contract` passes on Jolt and `box3d`; 512 boxes match bit-for-bit native vs. `wasm32` for all bodies; `@budget(max_heap_allocs: 0)` per step | planned |
| 2 | `packages/gpu_bgpu` (vendored `bgpu`, window-agnostic), `packages/window_bgpu` + decoupled pure-Blood desktop `SaveStore`/`OptionStore`/`AssetLoader`, optional `sdl3.Session.open_window_only` + native surface & present-mode seam, `wgsl` + `discards` header flag + `GpuCaps.shader_format` in `cook`/`gpu` | — | `render_proof` headless matches `SDL_GPU` within 2/255 with side-by-side frame times; windowed native `window_bgpu + gpu_bgpu` (zero C archives) and mixed `sdl3 + gpu_bgpu` both render and resize cleanly; WGSL-only shaders pass depth prepass discard tests | planned |
| 3 | `packages/baudio` (Ring 1 pure-Blood mixer + WAV/Vorbis + Ring 2 native WASAPI/ALSA/PulseAudio/CoreAudio sinks) | — | Scripted mix matches native `audio.Mixer` oracle; native device playback + offline render tests pass with zero SDL3 audio or `stb_vorbis` linked; `@budget(max_heap_allocs: 0)` steady mix | planned |
| 4 | `packages/web`, generalized multi-target `sausage.toml`, target-compatibility check (`check.target_incompatible`), `sausage build/run --target web` (`--web`), `examples/sandbox_web` | 1, 2 | Runs on a visible canvas and real GPU in Chrome, Firefox, and Safari (or documents which browser fails and why); budgets met. **Browser Go / Stop gate** | planned |
| 5 | `packages/baudio` AudioWorklet browser sink; browser saves (IndexedDB), options, and on-demand packs in `packages/web` | 3, 4 | Browser mix matches native mix; audio starts on first click/key in each browser; save survives tab close right after `Ok`; quota/refused store emits `core.Diagnostic` | planned |
| 6 | `packages/net_web` (WebRTC), `tools/rendezvous.ts` | 4 | `netlab.check_transport` passes between two tabs; `sandbox_netcode` runs with 1 browser host + 7 guests; hidden host tab tick stability measured for 10 minutes | planned |
| 7 | TURN relay, `relay_only`, rendezvous limits & abuse checks | 6 | Two peers blocked from direct P2P connect via relay; malformed messages and floods are refused | planned |
| 8 | Pluggable core backends in `packages/runner` + `.sausage/dev/host` (`window_bgpu`, `gpu_bgpu`, `box3d`, `baudio`, and `sdl3`/`jolt`/`audio`), `sausage dev --target`, `sausage new --preset blood\|sdl-jolt` + `--web`, guide text | 1, 2, 3, 4 | `dev_proof` scenarios pass hot-reload, DVR rewind, and looping on pure-Blood (`window_bgpu + gpu_bgpu + box3d + baudio`, with zero C/C++ archives required) and on `sdl-jolt` | planned |
| 9 | Flip `sausage new` default preset to pure-Blood (`blood`: `window_bgpu + gpu_bgpu + box3d + baudio` on desktop); keep `sdl-jolt` / `console` preset, optional `sdl3` window-only, and `games/ragball` green | 8, user sign-off | Benchmarks and native/web proofs meet all budgets; `sausage new` works with zero `build_deps.ts`; `games/ragball` + `compat/checks.toml` all green | planned |
| 10 | WebTransport cross-play (browser ↔ dedicated native host), `wasm32-emscripten` (`sdl3` + `jolt` via `emsdk`), and/or a standalone full pure-Blood desktop window/gamepad/haptics/IME library | 4, 6 | To be specified when a game or standalone project asks for it | undecided |

Slices 1, 2, and 3 are independent, immediately valuable on native desktop, and can be built in parallel. The merger adds a browser platform to `compat/checks.toml` with Slice 4.

## Alternatives considered

- **A single walled-off "web stack" separate from native:** Simpler to document, but forces games to tune on Jolt/`SDL_GPU` and ship on `bbox3d`/`bgpu`, blocks mixing ingredients natively, and makes future `emsdk` support awkward.
- **Automatic universal physics abstraction hiding Jolt vs. `bbox3d` differences:** Violates ADR 0074 Rule E—either silently drops features (`SixDof`, solver tuning) or traps games behind a lowest-common-denominator ceiling. Two-level honest APIs (shared `platform.Physics` bridge + direct backend API) avoid that wall.
- **`sdl3` window-only as the default desktop window ingredient for `blood`:** Gives full desktop gamepads, haptics, IME, and cursor lock immediately, but forces every default `sausage new` user to pull in `libSDL3.a` and C build tooling. Defaulting the `blood` preset to `window_bgpu` gives a genuine 100% pure-Blood zero-C stack and immediate ownership out of the box, while keeping `sdl3` window-only one dependency swap away until a full standalone pure-Blood desktop window/gamepad library exists.
- **Flipping `sausage new` to pure-Blood on day 1:** Premature while `bgpu`, `bbox3d`, and `baudio` are days old. Gating the default flip in Slice 9 on real proofs protects existing workflows (`games/ragball`).
- **`SDL_GPU` WebGPU backend + Jolt via Emscripten first:** Experimental/unreleased in SDL3, requires Asyncify and a C++ Emscripten toolchain, and gives none of the pure-Blood native benefits. Remains possible as a future `wasm32-emscripten` target (Slice 10).
- **Direct browser WebGPU bindings without `bgpu`:** Saves most of `bgpu`'s 1.5 MB gzipped footprint, but loses native `gpu_bgpu` parity and forces maintaining our own WebGPU wrapper. Remains the fallback if Slice 4 misses the size budget.
- **WebSockets or pixel streaming for browser play:** WebSockets suffer head-of-line blocking and require a central traffic server; pixel streaming costs a GPU per player.

## Limits & risks

- **Pre-mortem — upstream libraries stall or churn:** One author wrote `bgpu`, `bbox3d`, and `baudio` within days. *Mitigation:* pinned commits/vendors, thin Sausage wrapper packages, MIT licenses allowing forks, and Slices 1–3 proven natively before browser investment.
- **Pre-mortem — Blood FFI vendoring drift:** Vendoring `bgpu` and `baudio` native adapters under `vendor/` adds staging/update work compared to `.Git` deps. *Mitigation:* one pinned source tree per library, verified by `tools/build_deps.ts` / `sausage sync` and license checks, and removable if Blood later relaxes `allow_ffi` for audited `.Git` deps.
- **Pre-mortem — Chrome-only WebGPU reach:** If Firefox or Safari breaks on real GPUs, browser reach shrinks sharply. *Mitigation:* dropping JSPI removes the known Chrome-only blocker, and Slice 4 tests all three browsers before Slices 5–7 begin.
- **Pre-mortem — two-physics divergence in dual-target games:** A game keeping `jolt` on desktop and `box3d` on web will feel different in ragdolls and lack `SixDof` on web. *Mitigation:* the pure-Blood default preset uses `box3d` on *both* desktop and web; games intentionally mixing both use explicit comptime/target-package separation rather than hidden emulation.
- **Pre-mortem — strict NATs block WebRTC P2P:** Some networks allow no direct connection. *Mitigation:* emit `net.no_route` suggesting a TURN relay (Slice 7).
- **Performance:** Single-threaded WASM physics ran ~3.7x slower than native in the trial; heavy multi-character ragdoll scenes like Ragball are not promised in the browser.
- **Not in this ADR:** phones, WebGL2, browser threads, browser voice comms, browser mods, Steam on web, and browser ↔ native matches (Slice 10, `undecided`).
- **Security:** Browser pages run in the browser sandbox (requiring `wasm-unsafe-eval` under CSP). `tools/rendezvous.ts` is the only new internet-facing listener.

## As built *(departures, measurements and surprises only; seed `### Slice N` on acceptance)*
