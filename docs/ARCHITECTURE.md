# Sausage — Architecture & Principles Specification

**Project:** `precogg/sausage` (Blood Sausage)  
**Status:** Draft Baseline Architecture  
**Date:** 2026-12-23  
**Primary Driver:** A football game (11v11 physics-driven football, active ragdolls, 1–4 seat couch & online play)  
**Prototype Lineage:** [`gamestack`](file:///home/themoa/workspace/themindoverall/gamestack) (native SDL3 + Jolt + ENet + Blood UI/Anim proof) & [`bloodot`](file:///home/themoa/workspace/themindoverall/bloodot) (Blood-native CLI, dev bridge, freshness & capability isolation)

---

## 1. Vision & Core Thesis

**Sausage is a native game engine written in Blood, purpose-built for the agentic development era—the same way Blood is as a programming language.**

Traditional engines (Godot, Unity, Unreal) were designed around a human clicking a GUI editor: opaque binary/scene state, editor-managed import caches, global singletons, implicit lifetimes, and runtimes that log errors forever until an external timeout kills them. When humans and AI agents collaborate at high velocity, those assumptions become the primary bottleneck.

Sausage flips the design center:

- **Blood all the way down**, with thin, static-linked, batched C/C++ shims (`SDL3`/`SDL_GPU`, `JoltPhysics`, `ENet`, audio decode/DSP) isolated behind Blood's algebraic effect system (`service` / `layer` / `provide`).
- **Text is the source of truth.** LLMs have superpowers in text. Everything that can be text *is* text—canonical, diffable, schema-validated, and deterministically cooked into fast runtime binaries.
- **Observability is an engine primitive, not a bolt-on.** Headless rendering, structured state dumps, Game Tape, visual contact sheets/filmstrips, debug overlays, and golden oracles ship with the engine from day one.
- **The driver game drives the roadmap, never the abstractions.** Every feature is earned by a real need of that game, but engine packages contain **zero** football concepts.

---

## 2. Design Principles

### P1. Three-Ring Capability Isolation (Compiler-Enforced)
Blood's effect system and `allow_ffi` package boundaries enforce strict architectural hygiene at compile time:

| Ring | Package(s) | Capabilities / FFI | Testing & Velocity |
|---|---|---|---|
| **Ring 0 — Simulation** | `sim/` | Zero `needs`, zero FFI, pure Blood. Explicit `dt`, inputs, observations, RNG. | Millisecond unit tests, property tests, differential oracles, `@budget(max_heap_allocs: 0)`. |
| **Ring 1 — Game & Engine Logic** | `game/`, `sausage_ui`, `sausage_anim`, `sausage_render`, `sausage_observe` | Declares algebraic services (`needs { Physics, Gpu, Input, Audio, Net, Clock, Tape }`). **No `allow_ffi`.** | Runs identically against live native backends, in-memory mocks, deterministic replays, or fault-injected layers. |
| **Ring 2 — Native Backends & Entry Roots** | `sausage_jolt`, `sausage_sdl3`, `sausage_enet`, `sausage_audio`, generated/thin `bin` roots | Only layer allowed `allow_ffi`. Owns static-linked native libs, batched `@repr(C)` C ABI, and `provide { Live }` wiring. | Isolated native integration & benchmark suites. |

### P2. Text-First, Schema-First, Zero Hidden State
- No GUI-only inspector state, no `.godot/imported` cache drift, no opaque binary scene files.
- Rigs, colliders, materials, shaders, palettes, UI themes, input maps, audio mixes, venues/scenes, and test scenarios live in clean text (TOML/JSON/Blood DSL).
- `sausage cook` compiles source text + raw art (`.glb`, `.png`, `.jpg`, `.ttf`, `.wav`/`.ogg`, `.saus.wgsl`) into content-hashed runtime blobs under `build/assets/`. The game runtime **only** reads cooked outputs.

### P3. Religiously Follow Postel's Law (With Structured, Actionable Diagnostics)
Inspired by Blood's parser and compiler ergonomics:
- **Be liberal in what you accept at authoring boundaries** where intent is unambiguous: sensible defaults for optional fields, order-independent keys, case/shorthand normalization (e.g., hex or RGBA colors, degrees or radians when tagged, single-item or array), and canonical formatting.
- **Be strict and crystal-clear when something is genuinely wrong.** Never fail silently, never render a mystery black screen, never propagate `NaN` transforms, and never loop forever logging errors.
- Every cooker, loader, shader reflection, CLI, and runtime error emits a structured diagnostic:
  - Stable error `code` (e.g., `rig.unknown_joint`, `shader.binding_mismatch`, `manifest.missing_field`)
  - Exact `path` + line/field span
  - `expected` vs `actual`
  - Closest valid match ("did you mean `pelvis`?") and a concrete `fix` hint.

### P4. Headless Observability & Game Tape as Core Primitives
An agent should never be blind inside a running game:
- **True native headless GPU rendering** (already proven with `SDL_GPU` offscreen Vulkan in `gamestack`—no `xvfb-run` hacks or dummy-renderer segfaults).
- **Deterministic fixed-timestep stepping** with explicit tick counts and fail-fast exit on trap, leak, or assertion failure.
- **Game Tape (`sausage_tape`)** built into the engine: compact binary/NDJSON frame stream capturing inputs, poses, physics contacts/impulses, animation states, UI tree + hitboxes + focus, audio cues, and custom game events—queryable by tick, actor, or diff.
- **Zero-allocation steady state** verified with Blood's `@budget(max_heap_allocs: 0)` on hot tick/render/UI loops.

### P5. Visuals Built for Multimodal Agents (Not Just Human Eyes)
Raw screenshots alone hide subtle timing, physics, and layout defects. The engine natively produces **agent-legible visual artifacts**:
- **PNG everywhere** (replacing raw PPM so multimodal agents and tools inspect outputs directly).
- **Contact Sheets / Filmstrips**: N keyframes of an action (tackle, jump, pass, menu flow) composited into one annotated grid image with tick numbers, timestamps, and state tags.
- **Multi-Angle / Orthographic Turntables**: Front, side, top, and 3/4 views of any rig, prop, or scene in one image. *(Built with perspective cameras: `observe.turntable_cameras`, [ADR 0044](decisions/0044-icon-sheets-turntables-and-baked-portraits.md).)*
- **Semantic Debug Overlays** (toggleable via CLI/bridge): Colliders, joint limits/axes, contact normals/impulses, velocity vectors, world-space meter grids, camera frustums, and UI node bounding boxes + IDs + per-seat focus rings.
- **Dual Visual + Semantic Oracles**: Pair pixel diff heatmaps with structured text diffs (*"pixel diff 3.1%; pelvis Y −4.2 cm at tick 86; `resume` button shifted +12 px Y"*).

### P6. Golden Oracles & Deterministic Verification
- Every engine service supports deterministic seeding, synthetic input injection, and recorded-observation playback.
- Built-in support for **differential/golden oracles** (like the driver game's `port/diff` streams), seed sweeps, and mutation checks (verify an oracle actually catches an injected 1-bit divergence).
- **3-way build-hash freshness** (proven in `bloodot`): every dev/test run verifies `pre-build source hash == post-build source hash == running binary hash` so neither humans nor agents can ever inspect a stale binary.

### P7. Sub-Second Iteration & Zero-Pollution Shipping
- Batched `@repr(C)` FFI (`Capture` / `Flush` / `Queries` in one call per tick) beats per-object scripting/GDExtension bridges by an order of magnitude.
- Static-linked native deps (`libSDL3.a`, `libJolt.a`, `libenet.a`) built once and cached.
- **Strict ship vs. dev separation**: the production game binary contains zero dev bridge, zero test harness, zero file watcher, and zero debug tooling.

---

## 3. Verified Blood Toolchain Ground Truth

Lessons empirically verified in `bloodot` and `gamestack` (Blood `0.0.19`) that govern Sausage's design:

- **Traits are strictly pure.** Effectful engine APIs use `service` / `layer` / `provide` and plain functions, never effectful trait methods.
- **`linear` types enforce honest ownership.** GPU resources, physics worlds, network endpoints, and live sessions cannot be silently leaked or double-freed.
- **`@budget(max_heap_allocs: 0)`** on private test wrappers enforces zero per-tick allocations across simulation, physics capture/flush, animation pose blending, and UI layout.
- **`BLOOD_NO_VERDICT_CACHE=1`** must be set by the test runner whenever a test depends on external binaries, cooked assets, shaders, or visual baselines.
- **Workspace & FFI hygiene:** Only Ring 2 native backend packages enable `allow_ffi`. Consumer games depend on Ring 1 engine packages without ever needing `allow_ffi` in `sim/` or `game/`.
- **First-party Blood stdlib packages** (`cli`, `toml`, `walk`, `image`, `jsonrpc`, `diff`, `std.json`, `std.sys.Process`) allow the entire `sausage` CLI, cooker, bridge, and test client to be written in **pure Blood** (no Python glue required for core engine workflows).

---

## 4. Workspace & Repository Layout

### 4.1 The Engine Repo: `precogg/sausage`

```text
sausage/
├── workspace.blood
├── docs/
│   ├── ARCHITECTURE.md           # This specification
│   └── decisions/                # ADRs (0001-..., etc.)
├── packages/
│   ├── core/                     # Ring 0: V2, V3, Quat, Transform, Mat4, Color, Rect, rays and shapes, Rng, FixedStep, Diagnostics
│   ├── world/                    # Ring 0: Standardized Handle<T>, Pool<T> (SlotMap), SparseMap<K, V>, TransformGraph
│   ├── geo/                      # Ring 0: Meshes made by code to GSM2 bytes, 2D paths and gaps, scatter, placement (ADR 0038)
│   ├── scene/                    # Ring 1: Typed Blueprints (.bp.toml + Blood DSL), variant patching, Scenes (.scene.toml)
│   ├── platform/                 # Ring 1: Algebraic service contracts (Gpu, Render, Physics, Input, Window, Audio, Net, Clock, Tape)
│   ├── gpu/                      # Ring 1: Low-level Render-Graph API over `platform.Gpu` + cooked shaders
│   ├── render/                   # Ring 1: Opinionated stylized Forward+ renderer built ON TOP of `gpu` + debug overlay
│   ├── jolt/                     # Ring 2: JoltPhysics C++17 static lib + batched rigid/articulated C ABI shim
│   ├── sdl3/                     # Ring 2: SDL3 static lib + SDL_GPU backend + multi-device input + windowing
│   ├── host/                     # Ring 2 (dev only): Loads, swaps and rolls back game cdylibs for hot-reload
│   ├── runner/                   # Ring 2 (dev only): What `sausage dev` runs: window, GPU, physics, sound and input that outlive the game's code
│   ├── guest/                    # Ring 2 (dev only): The same services inside a reloadable game library
│   ├── audio/                    # Ring 2: Multi-bus SDL_AudioStream mixer + WAV/OGG/DSP + headless Audio Probe
│   ├── net/                      # Ring 2: ENet static lib + UDP transport + in-process `net.Chaos` fault injection
│   ├── netcode/                  # Ring 1: Quantized packing, delta compression, SeatRouter, interpolation & prediction
│   ├── anim/                     # Ring 1: Skeletons, packed clips, CPU pose blending, active-ragdoll pose sampling
│   ├── human/                    # Ring 1: Procedural humanoid reference figure and bind rig (ADR 0052)
│   ├── ui/                       # Ring 1: Declarative 0-alloc UI DSL, 4-seat focus, stages, transforms, canvases, masks, controls, themes, tree dump
│   ├── text/                    # Ring 1: Rich-text markup, locales, seat prompts, line breaking, typewriter and glyph motion (ADR 0015)
│   ├── script/                   # Ring 1 (optional): Sandboxed TS/JS modding & coroutines via pure-Blood PsychoScript
│   ├── edit/                     # Ring 1 (dev/editor only): Reusable editor kit (3D gizmos, picking, fly-cam, TOML writer)
│   ├── observe/                  # Ring 1: Game Tape, PNG/filmstrip compositor, visual/semantic diff, oracle harness
│   ├── bridge/                   # Ring 1: Dev/Test JSON-RPC bridge (step, inspect, snapshot/restore, capture, inject)
│   ├── client/                   # Ring 1: Typed Blood client to launch & drive games in tests/labs/tools
│   ├── look/                     # Ring 1: Sky, fog and camera effects as `.look.toml` files, presets, and going from one look to another (ADR 0045)
│   ├── save/                     # Ring 1: Save slots (checked container, backup recovery, migrations, write queue) and OS storage paths
│   ├── assets/                   # Ring 1: A game's asset files: names, the cooked folder, and the pack in a shipped program
│   ├── cook/                     # Ring 1: Incremental content-hashed asset & shader cooker (library + CLI)
│   └── cli/                      # Ring 1: The `sausage` front-door CLI + reusable game-CLI SDK
├── shaders/                      # Built-in WGSL shaders (shadow, forward/cel, ink, sky, ui, msdf, debug, tonemap)
├── vendor/                       # Pinned native sources/build scripts (SDL3, JoltPhysics, ENet)
└── examples/                     # Minimal engine labs & stress tests (zero football logic!)
    ├── sandbox_audio/           # The mixer checked by its samples, and what it costs
    ├── native_backends/          # Jolt, ENet and SDL_GPU together in one headless binary
    ├── render_proof/             # The renderer with a game's own surface shaders, glass (`-- --glass`), a full frame (`-- --load`), batches (`-- --batches`, `-- --batch-bench`) and an offscreen target
    ├── geo_proof/                # A place built by code with `geo`, on one sheet from six sides
    ├── sandbox_human/            # Character turntable, portrait and elbow deformation studies
    ├── sandbox_ragdoll/          # Articulated active-ragdoll lab + physics oracle
    ├── sandbox_render_graph/     # Custom low-level `sausage_gpu` render-graph demo
    ├── sandbox_ui_seats/         # 4-seat split-screen + focus UI lab
    ├── sandbox_ui_stage/         # Stages, canvases, masks, controls and a theme, by the GPU and without one
    └── sandbox_net_chaos/        # Loopback ENet + simulated 100 ms RTT / 2% drop test
```

### 4.2 A Consumer Game Repo (e.g., `precogg/my-game`)

```text
my-game/
├── sausage.toml                  # Game manifest: targets, cook manifests, shaders, labs, dev tools
├── sausage.lock                  # Pinned Blood + Sausage + native dep hashes
├── workspace.blood
├── sim/                          # Ring 0: Pure Blood football rules, AI, tactics, stats (zero engine deps)
├── game/                         # Ring 1: Football presentation, kit/uniforms, camera, HUD, audio cues, net protocol
├── app/                          # Ring 2 (thin): Production ship binary — wires `game` + `sausage` Live layers ONLY
├── dev/                          # Dev-only (NEVER shipped): Dev/test runner entrypoint (links `sausage_bridge`),
│                                 #   game-specific labs (`open-field`, `lineup`, `scrimmage`), and custom CLI verbs
├── editor/                       # Optional (NEVER shipped): Game-specific visual editor build using `sausage_edit`
│                                 #   (3D gizmos, venue/prop placement, inspector) writing canonical `.scene.toml`/`.bp.toml`
├── tests/                        # Pure sim tests + headless/rendered game tests using `sausage_client`
├── assets/                       # Source text manifests, WGSL game shaders (jersey SDF/palette), GLBs, audio, fonts
└── build/                        # Gitignored: cooked assets, dev binaries, evidence bundles, tapes
```

---

## 5. Front-Door CLI & Game-Owned Tooling

To get the best of `bloodot`'s frictionless front door **and** support deep, game-specific workflows (like the driver game's `pilot.py`, `suite.py`, `lineup`, `balance`, and differential oracles) **without ever polluting the production game binary**:

### 5.1 Two Clean Layers: Universal `sausage` CLI + Optional Game `dev/` Commands

1. **Universal Engine CLI (`sausage`) — the Front Door**
   Written in pure Blood (`packages/cli`). Every verb (except streaming `dev`) supports `--json` (single JSON object on stdout; raw logs isolated) and deterministic exit codes (`0` ok, `1` game/test failure, `2` usage/manifest error, `3` toolchain/dep drift, `4` crash/timeout, `101` Blood trap).

   | Verb | Purpose |
   |---|---|
   | `sausage doctor` | Verifies Blood, Clang/CMake, Vulkan/GPU (or software fallback), and cached static libs. |
   | `sausage new <name>` | Scaffolds a three-ring project (`sim/`, `game/`, `app/`, `dev/`, `tests/`, `sausage.toml`). |
   | `sausage cook` | Incrementally cooks what is in `assets/`. *(Built so far: textures, meshes and surface shaders, into `.sausage/assets/`; see [ADR 0017](decisions/0017-asset-files.md).)* |
   | `sausage check` | Cooks metadata if stale, runs `blood check`, verifies ring rules (no `allow_ffi` in `sim`/`game`, no dev imports in `app`). |
   | `sausage build [--release]` | Builds the **clean ship binary** (`app/`). Never links `bridge`, `observe` debug UI, or `dev/`. |
   | `sausage run [-- ...]` | Cooks + builds + launches the game. |
   | `sausage test [-k FILTER] [--tag T]` | Builds the **dev binary** (with 3-way build-hash stamp + `bridge`), sets `BLOOD_NO_VERDICT_CACHE=1` for integration tests, and runs all tests (Ring 0 pure + Ring 1 mock + native headless/rendered). |
   | `sausage dev` | *(Built so far: code reload, see [ADR 0008](decisions/0008-build-run-dev.md), textures, meshes and shaders in place, see [ADR 0017](decisions/0017-asset-files.md), and `sausage loop`, see [ADR 0010](decisions/0010-record-and-loop.md).)* Watches source/assets/shaders; hot-reloads data/shaders in place, or warm-restarts Blood code while snapshotting and restoring both Blood state *and* Jolt physics state over the bridge. |
   | `sausage lab <name> [args]` | Runs a game-registered lab/scenario through the dev binary (with `--headless`, `--ticks`, `--filmstrip`, `--debug-overlay`, `--tape`). |
   | `sausage editor` | Builds and launches the game's optional `editor/` target (never linked into `app/`). |
   | `sausage tape <inspect\|diff\|filmstrip>` | Queries a recorded Game Tape as text/JSON, diffs two runs, or renders a contact sheet from a tick window. |
   | `sausage x <verb> [args]` | Dispatches to a **game-owned CLI tool** declared in `sausage.toml` (compiled from `dev/`). *(Built, see [ADR 0042](decisions/0042-game-dev-commands-and-domain-tape-records.md).)* |
   | `sausage guide [topic]` | Prints concise, agent-readable reference topics (`json`, `rigs`, `render`, `ui`, `testing`, `tape`, `diagnostics`). |

2. **Game-Owned Dev CLI (`dev/` + `sausage_cli` SDK)**
   - Simple games need zero custom CLI code; `sausage` covers the full loop.
   - Complex games like the driver game build their own domain tools in `dev/` (in Blood, using `sausage_client`, `sausage_observe`, and `sausage_cli` helpers—replacing ad-hoc Python runners) and expose them via `sausage x <cmd>` (e.g., `sausage x lineup --club r51 --body big`, `sausage x oracle --seed 731`, `sausage x balance --matches 200`) or as a standalone `game-dev` binary.
   - Because `dev/` is a separate workspace member from `app/`, **zero dev/lab/bridge/oracle code ever enters the production binary**.

### 5.2 The Dev Bridge & 3-Way Freshness
Adapting `bloodot`'s proven design (and simplifying it because Sausage controls the entire main loop):
- Only the dev binary links `sausage_bridge`. It activates strictly when launched with a private IPC token/socket (or in-process test harness).
- **3-way freshness check**: `sausage` hashes sources + lock + cooked manifest hash before build, verifies after build, and checks the handshake hash reported by the running binary (`stale_build` / `sources_changed` fails immediately).
- **Bridge capabilities**: `step_ticks(n)`, `inject_input(seat, state)`, `read_state(query)`, `snapshot_world()` / `restore_world(blob)`, `capture_png(opts)`, `capture_filmstrip(spec)`, `set_debug_overlay(flags)`, `dump_ui_tree()`, `drain_audio_probe()`, `drain_tape()`.
- **Fail-fast guarantees**: Any Blood trap, leaked linear/GPU/Jolt resource, or unexpected `NaN` immediately aborts the test with a self-contained **evidence bundle** under `build/evidence/<test>/` (`actual.png`, `contact_sheet.png`, `diff.png`, `tape.ndjson`, `ui_tree.json`, `audio_log.json`, `error.json`).

---

## 6. Subsystem Architecture

### 6.0 High-Level Composition: World Containers, Dual-Parity Blueprints & Editor Builds

Traditional engines conflate four distinct concerns into one `Node`/`GameObject`/`AActor` tree: authoring templates, spatial attachment, runtime memory layout, and execution order. Sausage decouples them cleanly while shipping one blessed vocabulary so the ecosystem never fragments:

#### 1. Standardized Entity & Spatial Containers (`sausage_world` — Ring 0)
To prevent every Sausage game and library from inventing incompatible entity IDs and arenas—without forcing pure ECS scheduling onto gameplay—Sausage provides four simple, zero-magic, Ring 0 primitives:
- **`Handle<T>`**: Type-safe 64-bit generational handle (`index: u32, gen: u32`, `@derive(Copy, Eq)`). Eliminates raw `u32` ID collisions and dangling lookups.
- **`Pool<T>` (Generational SlotMap)**: O(1) insert/remove/lookup, cache-friendly dense iteration, zero allocations after reserve, trivially serializable for snapshots and replays.
- **`SparseMap<K, V>`**: Attach optional/sparse data to any `Handle<K>` without bloating core structs—giving games opt-in dynamic composition without archetype boilerplate or hidden system order.
- **`TransformGraph`**: Flat, depth-sorted contiguous arrays (`local`, `world`, `parent`, `socket`) for spatial attachment. One linear pass updates world transforms—no pointer-chasing OOP tree.

Games with fixed domain structure (like the driver game's 22 athletes + ball + explicit `Match`/`Play`/`Spot`/`Body` lifetimes) use plain structs + `Pool<T>` + `TransformGraph` in one explicit tick loop. Entity-heavy games (RTS, roguelike, factory) compose `Pool<T>` + `SparseMap<K, V>` using the exact same handle vocabulary, so reusable engine and community libraries interoperate cleanly.

#### 2. Dual-Parity Blueprints & Scenes (`sausage_scene` — Ring 1)
Blueprints (prefabs/variants) and Scenes (spatial placements) are **pure, typed data**, never live runtime node trees:
- **Text-first for hot-reload & external tools**: `.bp.toml` (typed templates with single-path `extends` variant deltas and named `sockets`) and `.scene.toml` (flat list of named placements, parent/socket attachments, transforms, and validated overrides). Zero synthetic `ExtResource` IDs, zero `.uid` sidecars, clean Git merges, instant hot-reload without recompiling, and direct export from **Blender** empties/collections via `sausage cook`.
- **Code-first parity (zero mandatory TOML)**: Blood code constructs and composes the **exact same** `Blueprint` / `Scene` structs (via ergonomic Blood builders / trailing blocks) whenever you are prototyping, writing tests, or generating procedural worlds—never forcing *"ugh, I have to write a `.toml` file just to stub this in."*
- **Lossless round-tripping**: Because code and text share one canonical schema, a procedurally built Blood scene or blueprint can be serialized directly to canonical `.scene.toml` / `.bp.toml` (`to_toml()`), diffed in text by agents, or reloaded live.
- **Postel's Law validation**: `sausage cook` and runtime loaders validate every `extends`, field name, socket, and asset reference with structured diagnostics (exact path, closest match, fix hint).

#### 3. Game-Owned Editor Builds (`editor/` + `sausage_edit`)
Instead of shipping a monolithic one-size-fits-all GUI editor with split-brain serialization, Sausage makes it trivial for any game to have its own **tailored in-game editor build** (`sausage editor`) with zero impact on the production binary (`app/`):
- `editor/` links `game` + `sausage_ui` + **`sausage_edit`** (engine-provided editor building blocks: 3D translate/rotate/scale gizmos, ray-pick selection, fly/orbit camera, schema-driven property inspector, hot-reload watcher, and comment-preserving `.scene.toml`/`.bp.toml` persistence).
- Because the editor runs on the game's real renderer/lighting/physics and reads/writes the exact same canonical TOML files, humans nudging props with 3D gizmos, Blender exports, and AI agents editing text in Git all share one unified source of truth.

---

### 6.1 Two-Tier Rendering: `sausage_gpu` + `sausage_render`

```mermaid
flowchart TB
    GAME["Game Presentation (e.g. a football game)"]
    RENDER["Tier 2: sausage_render (Opinionated Stylized Forward+ Pipeline)"]
    GPU["Tier 1: sausage_gpu (Low-Level Render-Graph & Resource API)"]
    SDL["Ring 2: sausage_sdl3 (Thin SDL_GPU Vulkan/DX12/Metal C Shim)"]

    GAME -->|"Viewports, Cameras, Meshes, Materials, Lights, FX, UI, Debug Flags"| RENDER
    GAME -.->|"Optional custom passes / future games"| GPU
    RENDER -->|"Declarative Pass Graph"| GPU
    GPU -->|"Batched Command Submission"| SDL
```

#### Tier 1: `sausage_gpu` (Low-Level Render-Graph API)
A clean, explicit, game-agnostic GPU abstraction over `SDL_GPU`:
- **Resources**: Typed handles (`BufferId`, `TextureId`, `SamplerId`, `PipelineId`, `ShaderId`), with `linear` or generation-checked lifetimes and explicit transient render-target pooling.
- **Shaders & Reflection**: WGSL (`.saus.wgsl`, [ADR 0035](decisions/0035-wgsl-shaders.md)) compiled by `bnaga`, in pure Blood, during `sausage cook` into SPIR-V (Vulkan). `bnaga` can also write HLSL and Metal, for when those platforms are targeted. Binding counts and uniform layouts come from shader reflection—never hand-duplicated in C structs.
- **Render Graph**: A frame is built as a small list of declarative passes (`PassDesc` declaring color/depth attachments, sampled textures, clear/load/store ops, viewport/scissor rects, and draw/compute commands). `sausage_gpu` validates pass edges, manages transitions, executes passes onto `SDL_GPU`, and supports **offscreen texture readback** (for PNG screenshots, contact sheets, and portrait baking).

What exists so far, and the limits, are in [ADR 0007](decisions/0007-gpu-and-render-as-built.md). Compute passes, DXIL and MSL are still to come.

#### Tier 2: `sausage_render` (Opinionated Default Pipeline on Top of `sausage_gpu`)
Ships with the engine and drives the driver game (keeping that game simple while proving `sausage_gpu` in production):
- **Standard Frame Graph**:
  1. **Shadow Pass** (directional sun shadow map, skinned + static + instanced)
  2. **Scene Pass** (linear HDR, configurable MSAA, per-viewport):
     - Skybox / gradient / dome
     - Instanced static meshes (stadiums, crowds, props)
     - Skinned skeletal meshes (shared per-frame joint storage buffer)
     - Dynamic primitives (field/ground decals, rings, trails, billboards/particles, boxes)
     - Optional outline/ink pass
  3. **Post-Process / Composite Pass** (tonemapping, color grading, screen wipes/transitions)
  4. **2D UI Pass** (quads, rounded rects, textured sprites/icons/portraits, MSDF text, scissor clipping)
  5. **Optional Debug / Agent Overlay Pass** (3D wireframe colliders, joints, contact normals, vectors, meter grid; 2D UI bounding boxes, node IDs, seat focus indicators)
- **Multi-Viewport Native**: A frame accepts `1..N` `Viewport` specs (e.g., 1–4 split-screen couch panes, each with its own camera, rect, and UI tree, plus offscreen render targets for player portraits or replay thumbnails).
- **Kept Meshes and Poses** ([ADR 0047](decisions/0047-kept-meshes-and-poses-on-the-gpu.md)): solid meshes that do not move go to the GPU once, in parts with a mesh, a material and a range of distance. Each pane and shadow map draws the parts it can see. Figures among them play clips from a table of poses that is there too, each at its own moment.
- **Zero Game-Specific Struct Fields**: Unlike `gamestack`'s prototype `DrawMesh` (which hardcoded `number` and `name_0..3`), `sausage_render` uses **generic Material + Instance Parameter Blocks** (four textures with a filter and a wrap mode each, twelve floats and flags per material, solid, see-through or adding light; four uints and four floats per instance). The driver game gives them its own meaning in `game/` and plugs in its own surface shaders.

### 6.2 Batched Articulated Physics: `sausage_jolt`

Built directly on `gamestack`'s proven batched C-ABI pattern (1 capture call + 1 flush call per tick instead of thousands of per-object FFI crossings).

Shapes, layers, joints with motors, removal, casts and debug lines are built, see [ADR 0012](decisions/0012-articulated-physics.md). Hulls, meshes, height fields and kinematic bodies are built too, see [ADR 0040](decisions/0040-physics-shapes-kinematic-motion-and-colliders.md).

- **Shapes**: Box, Sphere, Capsule, Compound/Offset local shapes, Static mesh/heightfield.
- **Articulated Rigs & Constraints**:
  - 6DOF, Swing-Twist/Cone, and Hinge joints with angular limits, local body/joint offsets, and motor/drive parameters.
  - Collision layers, bitmasks, and per-pair collision exclusion tables (supporting both structural ragdoll exclusions and runtime toggles like the driver game's animated-legs / ghost-mode switches).
  - Runtime mass scaling, sleep/wake control, damping, and world-space inverse inertia tensor capture (`BodyObs` includes local/world inertia or shape inertia support).
- **Rich Batched Capture & Queries**:
  - `capture(ids, out_obs)`: transforms, linear/angular velocity, inverse mass, contact summary, sleep flag.
  - `capture_contacts(out_contacts)`: detailed per-contact records (`body_a`, `body_b`, world point, normal, impulse magnitude) in a single batched buffer—replacing per-body contact polling.
  - `flush(cmds)`: central impulse, offset impulse (`r × J` torque), torque impulse, set velocity/spin, teleport (respecting exact drain-before-teleport semantics), layer/mass updates.
  - Queries: batched raycasts, sphere/capsule overlaps, swept shape casts.
- **Text Physics Rig Blueprints** *(built as `packages/rig`, see [ADR 0024](decisions/0024-figures-as-text-files.md))*: `.rig.toml` files with parts, shapes, masses, joints, limits, muscles and pairs that never touch, mirrored from one side, validated with Postel diagnostics, and swapped into a standing figure while the game runs. A figure follows a clip of `packages/anim` through `rig.PoseMap`, with an effort for each part ([ADR 0039](decisions/0039-gltf-cooking-and-anim-rig-bridge.md)).
- **Snapshot & Restore** *(built, see [ADR 0009](decisions/0009-physics-snapshots.md) and, for joints, [ADR 0012](decisions/0012-articulated-physics.md))*: Expose Jolt's `SaveState` / `RestoreState` through the shim for deterministic rollback/testing and `sausage dev` warm restart!

### 6.3 Skeletal Animation: `sausage_anim`

Evolves directly from `gamestack/anim`:
- Packed skeletons, 24/60 fps clips, root/gait stride metadata, and zero-alloc CPU pose blending/layering.
- Outputs both **GPU skinning matrices** (`JointMatrix[]`) and **physics target poses** (for active-ragdoll muscle drives in games like the driver game).
- Pure Blood (Ring 1): 100% unit-testable without GPU or physics.

### 6.4 Declarative Zero-Alloc UI: `sausage_ui`

Evolves directly from `gamestack/ui` (which already outperforms Godot's node-tree UI for Blood code):
- Trailing-block immediate/retained hybrid DSL (`v.anchor`, `v.pin_world`, `v.row`, `v.col`, `v.overlay`, `v.button`, `v.bar`, `v.text`, `v.image`).
- Pre-allocated arena buffers (`@budget(max_heap_allocs: 0)` steady state).
- Built-in **1–4 seat couch focus navigation** + mouse hover/click on seat 0.
- **Additions needed for full games**:
  - **MSDF/SDF font rendering** (cooked from `.ttf`/`.otf` in `sausage cook`) replacing quad/bitmap placeholders.
  - **Textured images, sprite atlases, icons, badges, and offscreen render-target views** (for portraits/replays).
  - **Scissor clipping & scroll containers.**
  - **Observability built in**: `ui.dump_tree()` emits canonical JSON/text of every widget's ID, rect, text, state, and seat focus; `ui.emit_debug_overlay()` draws node bounds onto the frame (IDs are still to come).
  - **Split screen**: `v.pane(key, rect, seat, body)` gives each seat its own layout, pins and focus in one shared tree.

### 6.5 Multi-Seat Input: `sausage_input`

- Supports simultaneous physical gamepads (`SDL_Gamepad` hot-plug & reconnect), mouse, and **split keyboard seats** (e.g., two players on one keyboard).
- Device-to-seat routing cleanly separated from gameplay logic.
- Action maps & user rebindings stored as plain text (TOML/JSON).
- **First-class Synthetic Input Service**: Tests, replays, and agent playtesters provide an `input.Scripted` or `input.Tape` layer with the exact same `Input` service contract—zero OS window focus or fake OS event hacks.

### 6.6 Observable Multi-Bus Audio: `sausage_audio`

**Built** in [ADR 0016](decisions/0016-audio-as-built.md), [ADR 0021](decisions/0021-sound-cues-and-synth.md) and [ADR 0050](decisions/0050-audio-bus-graph-dsp-and-streaming.md). The 48 kHz stereo mixer supports 64 resident voices, four listeners and eight concurrent streaming voices. The same mixer renders offline for sample tests.

- `platform.Audio` controls resident WAV/OGG playback, incremental Vorbis decode from compressed memory, push-PCM streams and sample-accurate scheduling. Device-clock observations stay out of simulation decisions.
- `sfx.Bank` binds named cues and snapshots to five standard buses and eleven Aux slots. A `.buses.toml` rack or typed `sfx.BusRack` defines the primary routes, parallel sends and DSP. A `.mix.toml` snapshot adjusts them without overriding player volume.
- `platform.AudioProbe` records calls for device-free tests. The runner exposes routes, meters and per-stream telemetry in `.sausage/dev/state.json`. Use `sausage guide audio` for audition commands and examples.

### 6.7 Networking & Prediction: `sausage_net` + `sausage_netcode`

Different genres require different netcode models (host-authoritative + snapshot interpolation + local proxy prediction for 330-body articulated physics like the driver game; full GGPO rollback for deterministic fighters/arcade; reliable RPC/state sync for co-op/turn-based). Sausage avoids forcing one monolithic replication framework and splits networking into two composable layers:

#### Layer 1: `sausage_net` (Transport & Deterministic Chaos — Ring 2)
- Thin `ENet` UDP host/client service (`Net`) with reliable ordered + unreliable sequenced channels, peer lifecycle, MTU handling, and live RTT/jitter/loss telemetry.
- **Built-in `net.Chaos` Layer**: Wraps loopback or live `Net` with deterministic seeded RTT, jitter, packet drop %, duplication, and reordering. Multi-peer chaos gates (like the driver game's 100 ms RTT / 2% loss full-match test) run deterministically in-process under `sausage test`—no external network proxy scripts.

#### Layer 2: `sausage_netcode` (Pure-Blood Building Blocks — Ring 1)
- **Wire Packing & Quantization**: Built on Blood's `bind.Pack` + bounded position quantization, **smallest-three quaternion packing** (32–48 bits vs. 128 bits—crucial for 330 articulated bones), delta compression against last-acked snapshot, and protocol + content-catalog hash handshake (mismatched builds fail fast with a clear diagnostic).
- **Multi-Seat-Per-Peer Routing (`SeatRouter`)**: First-class distinction between **Peer** (network connection), **Seat** (human player 0..N), and **Actor** (controlled entity), supporting multiple couch players per machine, drop-in/drop-out, team switches, host kick, and mid-match reconnect preserving seat identity.
- **Adaptive Clock Sync & Redundant Input Buffer**: Smooth client-to-host tick lead estimation (jitter buffer) + bundling the last 3–5 ticks of compact input commands per unreliable packet so single dropped datagrams cause zero input stalls.
- **Snapshot Interpolation Buffer**: Generic ring buffer of timestamped host snapshots with smooth linear/slerp interpolation and bounded extrapolation for remote entities.
- **Opt-In Prediction & Reconciliation**:
  - *Proxy / Local-Seat Prediction (driver-game default)*: Predict the local seat's movement, aim reticle, camera, and action feedback from unacked inputs, smoothly decaying visual error (`VisualOffset`) as authoritative snapshots arrive—zero local 330-body Jolt needed on guests.
  - *Full Rollback Hook (Future Deterministic Games)*: Reuses the exact same `GameState` (`bind.Pack`) + Jolt `SaveState`/`RestoreState` checkpoint machinery built for hot-reload and loop-tape.
- **Network Observability**: Per-channel bandwidth/drop metrics in Game Tape, plus **Host-vs-Guest Tape Diff** measuring mean/p95 tracking error (in meters) and score/event convergence automatically.

### 6.8 Incremental Asset Cooker: `sausage_cook`

*Built so far: PNG textures, cooked meshes, glTF models with their skeletons, clips and sockets ([ADR 0039](decisions/0039-gltf-cooking-and-anim-rig-bridge.md)), surface shaders, and WAV and OGG sounds, and where they go in a shipped program. See [ADR 0017](decisions/0017-asset-files.md). The rest of this section is the plan.*

- Generalizes `gamestack/cook` from hardcoded `players.json` into a clean, **content-hashed incremental pipeline** driven by text manifests (`sausage.toml` + asset manifests):
  - **Meshes & Rigs**: `.glb` → `.mesh` (vertex/index/skinning/bounds), `.anim` (skeleton + clips + gait metadata), `.physrig` (validated physics rig).
  - **Textures & Atlases**: `.png` → cooked texture/mipmap blobs or packed atlases.
  - **Fonts**: `.ttf`/`.otf` → MSDF atlas + metrics.
  - **Icons**: `.svg`/`.png` named in an `.icons.toml` → one color or MSDF sheet + metrics (built, [ADR 0044](decisions/0044-icon-sheets-turntables-and-baked-portraits.md)).
  - **Audio**: `.wav`/`.ogg` → normalized runtime audio assets.
  - **Shaders**: `.saus.wgsl` → SPIR-V behind a header with its resource counts.
- Supports **game-defined cooker hooks** (e.g., the driver game's composite player-body + hands + eyes assembly) cleanly via `dev/` without polluting core `sausage_cook`.
- Strict **Postel's Law diagnostics**: reports missing bones, mismatched UV channels, invalid shader bindings, or bad JSON paths with exact suggestions.

### 6.9 Observability, Game Tape & Oracles: `sausage_observe`

The centerpiece that makes Sausage uniquely agent-native:
- **Game Tape (`Tape` service)**: Structured ring-buffer and disk format (compact binary + lossless text/NDJSON exporter) recording per-tick inputs, physics/body summaries, contacts, UI snapshots, audio cues, and typed game events. Supports:
  - Live instant replay & film room scrubbing.
  - Agent post-mortem queries (`sausage tape inspect --play 3 --tick 142 --actor 7`).
  - Run-to-run divergence hunting (`sausage tape diff run_a.tape run_b.tape` → first diverging tick & field).
- **Visual Compositor**:
  - Direct PNG encoding (via Blood `image`).
  - **Filmstrip / Contact Sheet builder**: captures N ticks into a single tiled PNG with burned-in tick/timestamp/label headers.
  - **Turntable builder**: renders multi-angle orthographic/perspective views into one PNG.
  - **Perceptual + pixel diff heatmap** generator for visual regression checks.
- **Oracle & Mutation Harness**:
  - First-class API for golden-file and differential stream assertions (value match, f32 tolerance, seed sweeps, and built-in `--mutate` verification that proves the oracle catches injected regressions).

### 6.10 Live Hot-Reload & Loop-Tape Architecture (Handmade Hero Meets Blood)

Inspired by Casey Muratori's *Handmade Hero*—where a steady platform host keeps window, GPU, audio, and live memory alive while hot-swapping the game logic library and replaying looped input tapes—Sausage designs hot-reload into the **build-unit seam from day one**, and uses Blood's type introspection to go even further than C:

#### Steady Host vs. Reloadable Game Unit
- **In `sausage dev` (and `sausage editor`)**:
  - The **Platform Host** (`sausage-host`) stays alive permanently. It owns the OS window, `SDL_GPU` device & loaded GPU assets, `JoltPhysics` world, `SDL_AudioStream` mixer, `ENet` sockets, input devices, and live loop-tape buffer.
  - The **Game Logic** (`sim` + `game`) compiles into a versioned dynamic library (`libgame_dev_<hash>.so` via Blood `--emit cdylib`, or `--emit dylib` once Blood upstream stabilizes `--export-rt`).
  - Because `sim`/`game` only ever hold **opaque host IDs** (`MeshId`, `TextureId`, `BodyId`, `SoundId`, `Handle<T>`) and talk to the host through algebraic services (`Physics`, `Gpu`, `Audio`, `Net`, `Input`), every live GPU texture, Jolt body, audio buffer, and network socket **survives code reloads untouched**.
- **In `sausage build --release` (`app/`)**:
  - Host and game link **statically into a single zero-overhead native binary** with zero dynamic-library indirection.

#### The 4-Tier Automatic Reload Ladder
On every file edit (by you or an AI agent), `sausage dev` picks the fastest safe tier automatically:

| Tier | What Changed | Mechanism | State Preserved |
|---|---|---|---|
| **Tier 0: Data & Assets** | `.bp.toml`, `.scene.toml`, palettes, rigs, meshes, audio | Incremental `cook` → host swaps asset handle in place (~5–30 ms, zero compile). *Built for textures, meshes, sounds and figures.* | **100% live.** |
| **Tier 1: Shaders** | `.saus.wgsl` files | `bnaga` → `sausage_gpu` rebuilds affected pipelines; compile error keeps old shader live + shows exact diagnostic (~50–150 ms). *Built.* | **100% live.** |
| **Tier 2: Exact-Layout Code Swap** | Gameplay logic, AI, physics tuning, UI layout (same `GameState` schema) | Compile-time **`@derive(core.HotState)` structural layout hash matches** → fast binary handoff via Blood `@derive(bind.Pack)` (<1 ms) across the `cdylib` boundary (zero cross-image allocator or static-string lifetime hazards!), then clean `dlclose(old)`. *(Upgradable to zero-copy in-place swap when `--emit dylib --export-rt` ships.)* | **100% live** (exact frame, camera, physics). |
| **Tier 3: Migrating Code Swap** | **New feature added fields to `GameState`** (or renamed/removed fields) | Layout hash differs → old image exports `GameState` via `@derive(std.Json)` → new image imports it with **Postel's Law schema migration** (new fields initialize to their declared Blood defaults, removed fields drop cleanly with a log note, type-changed fields reset just that field with a warning) + calls `on_reload()` to load any newly referenced assets. | **~99% live!** Ask an agent for a brand-new feature while playtesting and watch it appear mid-play without closing the window. |

#### Safety Net: Trap Firewall & Automatic Rollback
- Before every Tier 2/3 swap, the host retains the pre-swap `GameState` snapshot + Jolt `SaveState` + previous working `cdylib`.
- If a new build fails to compile, or **traps on its first reloaded tick** (`blood_cdylib_last_trap()`), the host catches it, **rolls back to the previous working library and snapshot**, displays a non-blocking error banner, and streams the structured diagnostic over `sausage dev --jsonl` so an agent can immediately fix and re-trigger the reload—your playtest never crashes.

#### Clear "In-Bounds" Rules (Enforced by `sausage check`)
To make staying reload-safe obvious for both humans and agents:
1. One explicit root `GameState` struct with `@derive(core.HotState, bind.Pack, std.Json)` (every field serializable with explicit defaults; no fixed-size arrays, see [ADR 0005](decisions/0005-hot-reload-seam-as-built.md)).
2. Zero hidden global mutable state outside `GameState` and zero raw C pointers inside `GameState` (always opaque host IDs).
3. Idempotent `on_reload()` hook for registering newly added shaders/assets/UI resources.
4. `sausage check` warns immediately if a type breaks `HotState` bounds—never surprising you mid-session.

#### Live Loop-Tape (Playtest → Record → Loop → Live-Edit)
*(Steps 1-3 are built, see [ADR 0010](decisions/0010-record-and-loop.md). An agent can also ask the player for a tape, see [ADR 0011](decisions/0011-ask-the-player.md), and gets filmstrips of before and after, see [ADR 0013](decisions/0013-pictures-of-play.md). The speed of step 4 is not built.)*

Directly uniting hot-reload with `sausage_observe`:
1. While playtesting, press **F5** (or run `sausage loop record`): host captures a **checkpoint** (`GameState` + Jolt `SaveState`) at tick `T0` and records every seat's `InputState` through `T1`.
2. Press **F5** again (`sausage loop play`): the host continuously restores `T0` and replays `T0..T1` in real time.
3. Edit gameplay code, muscle parameters, Blueprints, or shaders (or ask an agent to tweak the tackle feel): every save hot-reloads *inside the live loop*, letting you watch the exact same 5-second play evolve in real time.
4. An agent can run the exact same `(checkpoint_T0, inputs_T0..T1)` tape **headless at 1000× speed**, inspect before/after filmstrips, and push the verified reload straight into your open window.

### 6.11 Sandboxed Scripting & Modding: `sausage_script` (PsychoScript in Blood)

For user mods, mutators, event-driven sequences, and live dev scripting, Sausage ships an optional Ring 1 package wrapping [`anomalyco/psychoscript` (Blood)](https://github.com/anomalyco/psychoscript/tree/dev/blood)—a **100% pure-Blood ECMAScript/TypeScript bytecode compiler, VM, GC, and durable snapshot engine** (`caps: []`, zero FFI):

- **Ring-1 Native & Zero C Sandbox Risk**: Wired directly through Blood's algebraic `ps.Host` service—no Lua/QuickJS/Wasm C glue and zero `allow_ffi` in game code.
- **Confined Untrusted Mod Safety**: No ambient `fs`, `net`, `eval`, or timers; strict instruction, memory, and output budgets (`ps.Limits`). Community mods and host-pushed lobby mutators cannot escape the sandbox, infinite-loop, or OOM the game.
- **TypeScript/JS = LLM + Modder Superpower**: Built-in TypeScript support (`set_typescript`) makes mod authoring effortless for both human modders and AI agents.
- **Resumable Coroutines + Durable Snapshots (`PSB1`)**: Scripts can `await` game events or tick delays (`PS_CB_SUSPEND`) and serialize their entire live VM state (`toBytes`/`fromBytes`) straight into Sausage's `GameState` checkpoints—surviving hot-reloads, loop-tape checkpoints, and save/load cleanly.
- **Clear Performance Boundary**: Blood (`sim` + `game`) owns 60 Hz simulation, physics, rendering, UI, and netcode. `sausage_script` is strictly for **mods/mutators**, **event-driven coroutines** (cutscenes, stadium shows, tutorials/drills, quests, dialogue), and the **live `sausage dev` REPL**—using coarse-grained/event hooks rather than per-body per-tick VM calls.

### 6.12 The Unifying Spine: Checkpoint + Input Stream

A deliberate architectural goal of Sausage is that **one** core primitive—**Checkpoint (`GameState` + Jolt `SaveState` + optional `PSB1` PsychoScript snapshot) + Input Stream**—powers five major subsystems with zero duplicated state-capture plumbing:
1. **Live Hot-Reload & Trap Rollback** (`sausage dev`)
2. **Handmade Hero Live Loop-Tape** (`Record → Loop → Edit`)
3. **Game Tape, Film Room & Golden Oracles** (`sausage_observe`)
4. **Save/Load & Resumable Mod/Cutscene Scripts** (`sausage_script`)
5. **Optional Rollback Netcode & Host/Guest Divergence Diffing** (`sausage_netcode`)

---

## 7. Phased Roadmap (Driver-Game-Led, Horizon-Aligned)

Each phase delivers general-purpose Sausage subsystems and proves them immediately against a concrete vertical slice of the driver game (plus a tiny football-free example in `sausage/examples/`).

### Phase 0 — Bootstrap `precogg/sausage`, Steady-Host Hot-Reload Seam & Agentic Core
- Initialize `precogg/sausage` workspace with strict Ring 0 / Ring 1 / Ring 2 separation (`core`, `world`, `scene`, `platform`, `gpu`, `render`, `jolt`, `sdl3`, `net`, `anim`, `ui`, `observe`, `bridge`, `client`, `cook`, `cli`).
- Migrate the proven static-dep build (`SDL3`, `JoltPhysics`, `ENet`) and baseline renderer/UI/anim from `gamestack`, stripping out all football-specific structs (`kit`, jersey fields on `DrawMesh`, hardcoded player cooker).
- **Build the steady-host / reloadable-`cdylib` seam early** (`@derive(core.HotState)` layout fingerprint + Tier 0/1/2/3 hot-reload + trap-rollback) so every subsequent subsystem honors opaque host handles and `HotState` by construction.
- Stand up the **`sausage` CLI** (`doctor`, `cook`, `check`, `build`, `run`, `test`, `dev`, `lab`, `guide`, `--json`, 3-way build hash) and **`sausage_observe`** (native PNG capture, filmstrip compositor, basic 3D/2D debug overlay, structured state/UI dump).
- **Proof Milestone:** `examples/sandbox_render_graph` and `examples/sandbox_ui_seats` pass headless + visual filmstrip checks via `sausage test --json`, and live-edit logic + new `GameState` fields without closing the window in `sausage dev`.

### Phase 1 — Articulated Active-Ragdoll Physics (`sausage_jolt` + `sausage_anim`) & Live Loop-Tape
- *(Built, see [ADR 0012](decisions/0012-articulated-physics.md).)* Upgrade `sausage_jolt` with capsules/spheres/compounds, collision layers/masks/pair exceptions, 6DOF/hinge/swing-twist constraints, dynamic mass/layer toggles, inverse inertia capture, detailed batched contact pairs, ray/shape casts, and `SaveState`/`RestoreState`.
- Wire `Jolt.SaveState` + `GameState` checkpoints into **Live Loop-Tape** (`Record → Loop → Hot-Reload` in `sausage dev` and headless filmstrip comparison).
- *(Built, see [ADR 0024](decisions/0024-figures-as-text-files.md).)* Add declarative text Physics Rig Blueprints to `sausage_cook`.
- *(Built as `platform.PhysicsLines`.)* Add `sausage_render` collider/joint/contact-vector debug overlay.
- **Proof Milestones:**
  1. `examples/sandbox_ragdoll` passes automated active-ragdoll stability + filmstrip checks in `sausage`.
  - *Until then, `games/ragball` is the first whole game on the engine: see [ADR 0031](decisions/0031-games-in-this-repository.md).*
  2. **Open Field 1v1** (`port/sim` + 15-bone active ragdoll) runs natively on Sausage with **zero Godot**, validated against the driver game's paired body/contact oracle (`port/pilot.py body`) with a tape diff + contact sheet.

### Phase 2 — Multi-Viewport Rendering, Rich UI & Multi-Seat Input
- **Renderer (`sausage_render`)**: Multi-viewport split-screen (1–4 panes + offscreen targets), instanced static meshes, decals/trails/particles/rings, skybox, custom game material/instance uniform blocks (for the driver game's cel/palette/jersey-SDF shaders).
- **UI (`sausage_ui`)**: MSDF font cooking & rendering, textured icons/badges/portraits, scissor clipping, `dump_tree()` + visual hitbox overlay.
- **Input (`sausage_input`)**: 4-seat gamepads + split keyboards, hot-plug, text action maps, synthetic input service.
- **Proof Milestone:** **11v11 Scrimmage** playable locally (1–4 couch seats, menus, play calling, HUD, score replay) natively on Sausage at 60+ Hz, verified by headless scenario + filmstrip + allocation-budget tests.

### Phase 3 — Audio, Venues/Crowd, Online Net & Native Film Room
- **Audio (`sausage_audio`)**: Routable mixer, bus DSP, streaming, scheduled playback and headless probe. *Built in [ADR 0050](decisions/0050-audio-bus-graph-dsp-and-streaming.md).*
- **Networking (`sausage_net` + `sausage_netcode`)**: `net.Chaos` fault-injection layer, quantized/delta packing, `SeatRouter`, proxy prediction, host-vs-guest tape diff, and the driver game's match/lobby transport.
- **Venues & Presentation**: Instanced stadium/crowd/props, offscreen portraits, replay wipes/post-FX.
- **Game Tape & Film Room**: Engine-native `sausage_tape` powering both the driver game's Film Room and `sausage tape inspect/diff`.
- **Proof Milestone:** Full match parity with the driver game on Sausage—**Godot layer completely retired**.

### Phase 4 — Horizon & Multi-Game Hardening
- Cross-platform builds & shaders: Windows x86-64 (DXIL / Vulkan) and macOS (MSL) via `bnaga`.
- Game-owned visual editor kit (`sausage_edit`: 3D gizmos, ray picking, inspector, comment-preserving TOML writer).
- Optional `sausage_script` integration wrapping pure-Blood PsychoScript for sandboxed mods, mutators, coroutine sequences, and live dev REPL.
- Upgrade Tier 2 hot-reload to zero-copy in-place swap once Blood upstream stabilizes `--emit dylib --export-rt`.
- Stress-test the lower-level `sausage_gpu` render-graph API with a second non-football prototype (e.g., different art style / lighting / compute pass) to prove engine generality.
- Optional `sausage mcp` thin proxy over the same JSON-RPC bridge if agent ergonomics benefit from it.

---

## 8. Open Decisions to Settle Next (First ADRs in `precogg/sausage`)

1. ~~**Consumer Dependency Mechanics in Blood**~~ — **Settled in [ADR 0004](decisions/0004-consumer-dependencies-and-sync.md)**: 100% static linking for ship/console builds + incremental `sausage sync` into gitignored `.sausage/` (explicitly transitional for Blood sources as Blood's package manager matures; permanent cache for per-target static native archives).
2. ~~**Shader Authoring & Binding Convention**~~ — **Settled in [ADR 0007](decisions/0007-gpu-and-render-as-built.md)**: a game's shader is a surface that includes `shaders/surface.part.saus.wgsl`, and needs no C changes. Effects for text and for the 2D draw list include `text_fx` or `ui_fx` instead ([ADR 0015](decisions/0015-rich-text-prompts-and-i18n.md), [ADR 0036](decisions/0036-ui-stage-transforms-canvas-and-fx.md)).
3. **Physics Determinism & Precision Envelope**: Define the exact Jolt solver settings, fixed-step policy, and cross-machine tolerance contract for golden physics oracles (especially matching the driver game's 15-bone active-ragdoll baseline).
4. **Game Tape Schema**: Choose the compact binary + NDJSON envelope for `sausage_tape` so engine channels (physics, UI, audio, net) and arbitrary game-specific event payloads compose cleanly without tight coupling.
