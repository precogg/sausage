# Sausage — Architecture & Principles Specification

**Project:** `precogg/sausage` (Blood Sausage)  
**Status:** Draft Baseline Architecture  
**Date:** 2026-12-23  
**Primary Driver:** A physics-driven multiplayer game with active ragdolls, local seats, and online play

---

## 1. Vision & Core Thesis

**Sausage is a native game engine written in Blood, purpose-built for the agentic development era—the same way Blood is as a programming language.**

Traditional engines (Godot, Unity, Unreal) were designed around a human clicking a GUI editor: opaque binary/scene state, editor-managed import caches, global singletons, implicit lifetimes, and runtimes that log errors forever until an external timeout kills them. When humans and AI agents collaborate at high velocity, those assumptions become the primary bottleneck.

Sausage flips the design center:

- **Blood all the way down**, with thin, static-linked, batched C/C++ shims (`SDL3`/`SDL_GPU`, `JoltPhysics`, `ENet`, audio decode/DSP) isolated behind Blood's algebraic effect system (`service` / `layer` / `provide`).
- **Text is the source of truth.** LLMs have superpowers in text. Everything that can be text *is* text—canonical, diffable, schema-validated, and deterministically cooked into fast runtime binaries.
- **Observability is an engine primitive, not a bolt-on.** Headless rendering, structured state dumps, Game Tape, visual contact sheets/filmstrips, debug overlays, and golden oracles ship with the engine from day one.
- **Real games drive the roadmap.** Each feature serves a concrete game need, and engine packages stay game-agnostic.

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
- **True native headless GPU rendering** (offscreen Vulkan through `SDL_GPU`).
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
- Built-in support for **differential/golden oracles**, seed sweeps, and mutation checks (verify an oracle actually catches an injected 1-bit divergence).
- **3-way build-hash freshness**: every dev/test run verifies `pre-build source hash == post-build source hash == running binary hash` so neither humans nor agents can ever inspect a stale binary.

### P7. Sub-Second Iteration & Zero-Pollution Shipping
- Batched `@repr(C)` FFI (`Capture` / `Flush` / `Queries` in one call per tick) beats per-object scripting/GDExtension bridges by an order of magnitude.
- Static-linked native deps (`libSDL3.a`, `libJolt.a`, `libenet.a`, `libsodium.a`) built once and cached.
- **Strict ship vs. dev separation**: the production game binary contains zero dev bridge, zero test harness, zero file watcher, and zero debug tooling.

---

## 3. Verified Blood Toolchain Ground Truth

The line `toolchain` in the root's `workspace.blood` says which version of Blood builds Sausage. How it works, and how to raise it, is in [3.1](#31-the-version-of-blood-and-how-to-raise-it).

Lessons from the early prototypes (Blood `0.0.19`) that govern Sausage's design:

- **Traits are strictly pure.** Effectful engine APIs use `service` / `layer` / `provide` and plain functions, never effectful trait methods.
- **`linear` types enforce honest ownership.** GPU resources, physics worlds, network endpoints, and live sessions cannot be silently leaked or double-freed.
- **`@budget(max_heap_allocs: 0)`** on private test wrappers enforces zero per-tick allocations across simulation, physics capture/flush, animation pose blending, and UI layout.
- **`BLOOD_NO_VERDICT_CACHE=1`** must be set by the test runner whenever a test depends on external binaries, cooked assets, shaders, or visual baselines.
- **Workspace & FFI hygiene:** Only Ring 2 native backend packages enable `allow_ffi`. Consumer games depend on Ring 1 engine packages without ever needing `allow_ffi` in `sim/` or `game/`.
- **First-party Blood stdlib packages** (`cli`, `toml`, `walk`, `image`, `jsonrpc`, `diff`, `std.json`, `std.sys.Process`) allow the entire `sausage` CLI, cooker, bridge, and test client to be written in **pure Blood** (no Python glue required for core engine workflows).

### 3.1 The version of Blood, and how to raise it

`toolchain: "X.Y.Z"` in a `workspace.blood` is a pin. Any `blood` from 0.0.19 on that is started in that folder or below runs that version in its own place. So the machine's default version does not matter here, and stays what other projects need.

- **The nearest `workspace.blood` counts, and only that one.** It does not take a pin from a workspace further up, and a pin in a member's `package.blood` is ignored. So each game has its own pin, and so has each workspace that a tool of ours writes.
- **`sausage new` gives a game the engine's pin.** `sausage sync`, and each command that syncs, says when a game has another or none (`sync.other_toolchain`), and changes nothing.
- **A missing version:** 0.0.19 gets it by itself. Later ones ask first, and refuse where nobody can answer, which is so in CI and under agents: then run `blood toolchain install X.Y.Z` once. On Windows Blood cannot download one, as its guide says, so install it by hand.
- **`BLOOD_TOOLCHAIN=X.Y.Z`** goes before every pin, and `BLOOD_TOOLCHAIN=local` switches them off.
- **While `sausage dev` runs:** a new pin counts from the next build on, and that library is refused (`hot.other_blood`), as another Blood built the program around the game. End `sausage dev` and start it again.
- **Blood started from Blood:** what a pinned Blood starts, such as a program under `blood run` and every test, has `BLOOD_TOOLCHAIN_ACTIVE` in its environment, and a `blood` started from there goes by no pin. Take it out, as `blood_command` in `packages/cli/src/main.blood` does.
- **A cache that others may write to:** 0.0.23 does not use `~/.cache/blood`, or `toolchain` in it, when the group may write there. It says so on each run and works in `/tmp`. An older Blood made them so where the umask is 002, as on many Linux systems. The cure is `chmod go-w ~/.cache/blood ~/.cache/blood/toolchain`.

To raise it, keep the old version number for `--from`. If the installed Blood is the target version, `BLOOD_TOOLCHAIN=local` lets it run in a workspace that still pins the old one.

1. In the root, run `blood toolchain install X.Y.Z`, `blood toolchain use X.Y.Z` and `blood pkg update`, as `package.lock` pins Blood's own packages to the same version. Preview the bundled migrations with `blood rewrite --to X.Y.Z --from OLD`. Review the diff and repeat with `--apply --allow-dirty`. Then run `blood check` and `blood build packages/cli -o build/sausage`.
   `bun tools/release.ts bump X.Y.Z`, with the version that `VERSION` has already, then writes the new pin into the CLI.
2. In `games/ragball`, `examples/fireflies`, `examples/sandbox_nav` and `examples/sandbox_scene`, run `blood toolchain use X.Y.Z`, `../../build/sausage sync` and `blood pkg update`. Repeat both rewrite commands with one `--in DIR` per game source directory to exclude generated files under `.sausage`. In `examples/dev_proof/fixture` only change the pin. Check its migrations in a synced copy.
3. Write `packages/core/licenses/blood.txt` again, out of the licences in `~/.blood/toolchains/vX.Y.Z`.
4. Write the version and its SHA-256 into `tools/release/Dockerfile`, `.github/workflows/release.yml` and `tools/mac.ts`. `bun tools/release.ts check` says when they are forgotten.
5. Run all of the checks in [AGENTS.md](../AGENTS.md). The tests of `packages/cli` name a game or a licence that was forgotten.

### 3.2 The version of the engine

`VERSION` holds it, as three numbers. `bun tools/release.ts bump X.Y.Z` writes it there, into each `packages/*/package.blood` and into `packages/cli/src/version.blood`, and `bun tools/release.ts check` says where they differ. Right after the tag `vX.Y.Z`, `main` gets the next version, as the check refuses one that is released from another commit. `sausage --version` tells it, with `-dev` for a program built in a checkout ([ADR 0104](decisions/0104-releases-versioning-and-installation.md)).

**Which engine a game gets:** `[engine] version = "X.Y.Z"` in its `sausage.toml` is a release, in `~/.sausage/toolchains/vX.Y.Z` (`%LOCALAPPDATA%\Programs\Sausage` on Windows, or `SAUSAGE_DIR`), and `path = "../sausage"` is a checkout. For a release, `sausage` hands the whole command line over to that release's own program. These go before the game's file, in this order:

- **`--engine PATH`, then `SAUSAGE_HOME`:** an engine's folder.
- **`SAUSAGE_TOOLCHAIN`:** a version, or `local` for the program that was called.

**While `sausage dev` runs, its engine stays.** Each sync says in `.sausage/staged-engine.json` which engine it brought, and each `sausage dev` holds a lock in `.sausage/dev/sessions/`. A command that would bring another engine is refused (`sync.dev_running`), a build after another pin too (`dev.other_engine`), and a library of another engine is not loaded (`hot.other_engine`). `sausage dev --stop` ends one of any version.

**Commands work in any folder of a project.** `sausage` goes to the nearest `sausage.toml` above. Paths that you type count from your own folder.

**Getting releases:** `sausage toolchain install|list|default|use|uninstall` and `sausage update`, which `sausage guide releases` explains. They run the system's `curl`, `tar` and SHA-256 program ([fetch.blood](../packages/cli/src/fetch.blood)), believe an archive only where two lists agree on it ([release.blood](../packages/cli/src/release.blood)), look at every name in it before they unpack it ([archive.blood](../packages/cli/src/archive.blood)), and put it in place with one rename ([install.blood](../packages/cli/src/install.blood)). A release that a game asks for and that is not there is only got after a yes at a terminal, or with `SAUSAGE_TOOLCHAIN_AUTO=1`. There is no public release yet, so for now these commands need `SAUSAGE_RELEASE_URL`.

**Making a release:** say in [UPGRADE.md](UPGRADE.md) what a game has to change, under the new version. Then:

- `bun tools/release.ts package` packs the archive for this system into `build/release`: the command, the packages without their own tests, each native library once, the guides, and the licences. The same files give the same bytes. The native libraries have to be built with `--with voice`.
- `bun tools/release.ts verify ARCHIVE` installs it into an empty folder, and makes, tests, builds, plays and reloads games with it. It takes about a minute. On Linux it also refuses what needs a later glibc than 2.31, which an archive that is packed on a newer system does: `--any-glibc` leaves that out.
- `bun tools/release.ts package --container` does both in Debian 11 ([Dockerfile](../tools/release/Dockerfile)), as for a real release on Linux. It takes the commit that is checked out, and plays nothing, as that system's software driver for Vulkan is too old. Run `verify --any-glibc` on the archive outside for that.
- The tag `vX.Y.Z` starts [release.yml](../.github/workflows/release.yml), which does the same on GitHub, for Windows too. It publishes only when the variable `SAUSAGE_PUBLIC` is `yes` and somebody lets the environment `release` go on. Run by hand, it publishes nothing. The list of releases is kept in the branch `release-site`.
- To take a release back, add its version to `revoked_versions` in `release/stable.json` on that branch, and raise `sequence` by one.

People without `sausage` install with [install.sh](../tools/install/install.sh) or [install.ps1](../tools/install/install.ps1). These check an archive as `sausage toolchain install` does, and use the same locks. A change to one of the three has to go into all.

An engine of another version than the program is refused (`toolchain.version_mismatch`): use the `build/sausage` of that checkout. `SAUSAGE_OFFLINE=1` also keeps Blood off the network.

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
│   ├── geo/                      # Ring 0: Meshes made by code to GSM2 bytes (with glow and shape keys, ADR 0065), 2D paths and gaps, scatter, placement (ADR 0038)
│   ├── nav/                      # Ring 0 (optional): NavMesh, NavGrid/LayeredNavGrid, FlowField, ContextSteer16, TTC separation & off-mesh links (ADR 0082)
│   ├── nav_bake/                 # Ring 0 (optional): NavMesh out of a 3D level of boxes, hulls and triangles, exact at their edges (ADR 0096)
│   ├── jobs/                     # Ring 0 (optional): Work over many ticks: `JobQueue`, `WorkBudget`, `Cadence` (ADR 0100)
│   ├── scene/                    # Ring 1 (optional): Typed Blueprints (.bp.toml + Blood DSL), variant patching, Scenes (.scene.toml) (ADR 0081)
│   ├── scene_physics/            # Ring 1 (optional): Bodies and areas out of a resolved scene, kept in line with edits (ADR 0088)
│   ├── platform/                 # Ring 1: Algebraic service contracts (Gpu, Render, Physics, Input, Window, Host, Audio, Net, Clock, Tape)
│   ├── effort/                   # Ring 1 (optional): What a frame may spend on work that can wait, such as uploads: `EffortGovernor`, `EffortProfile` (ADR 0100)
│   ├── gpu/                      # Ring 1: Low-level Render-Graph API over `platform.Gpu` + cooked shaders
│   ├── render/                   # Ring 1: Opinionated stylized Forward+ renderer built ON TOP of `gpu` + debug overlay
│   ├── jolt/                     # Ring 2: JoltPhysics C++17 static lib + batched rigid/articulated C ABI shim
│   ├── sdl3/                     # Ring 2: SDL3 static lib + SDL_GPU backend + multi-device input + windowing
│   ├── host/                     # Ring 2 (dev only): Loads, swaps and rolls back game cdylibs for hot-reload
│   ├── runner/                   # Ring 2 (dev only): What `sausage dev` runs: window, GPU, physics, sound and input that outlive the game's code
│   ├── guest/                    # Ring 2 (dev only): The same services inside a reloadable game library
│   ├── audio/                    # Ring 2: Multi-bus SDL_AudioStream mixer + WAV/OGG/DSP + headless Audio Probe
│   ├── net/                      # Ring 2: ENet and libsodium static libs + UDP transport behind `platform.Net` and `platform.Sockets`
│   ├── net_dev/                  # Ring 2 (dev only): The sockets of `net` in the program around the game, so that a reload keeps them (ADR 0074)
│   ├── steam/                    # Ring 2: libsteam_api loaded at run time; lobbies behind `platform.Online`, Steam Datagram Relay behind `platform.Net` (ADR 0068); Deck, Big Picture, overlay and keyboard over `platform.Host` and `Window` (ADR 0073); achievements, stats and Steam Cloud behind `awards.Storefront` and `save.Cloud` (ADR 0094); DLC and the Workshop as `steam.Content` (ADR 0089)
│   ├── content/                  # Ring 1: Optional packs on request (`content.Delivery`, `LocalDelivery`), and packs and mods from a store (`content.Shop` over `content.Store`), for a game that names it (ADR 0089)
│   ├── content_dev/              # Ring 1 (dev only): Disk faults for its tests (`content_dev.ContentChaos`) and a small shipped game (ADR 0089)
│   ├── netlab/                   # Ring 1 (dev only): Seeded in-process network (`netlab.Chaos`) + host-and-guests lab and report (ADR 0062)
│   ├── netcode/                  # Ring 1: Quantized packing, delta compression, seats, interpolation & local prediction (ADR 0079)
│   ├── voice/                    # Ring 1 (optional): Radio channels and voices from where somebody stands, over the session's link; no microphone or codec of its own (ADR 0075)
│   ├── voice_native/             # Ring 2 (optional): The microphone over SDL3 and speech over a static libopus, behind `voice.Mic` and `voice.Codec`; built with `--with voice` (ADR 0075)
│   ├── voice_dev/                # Ring 2 (dev only): Both of them in the program around the game, so that a reload keeps the microphone and frees old codecs (ADR 0075)
│   ├── anim/                     # Ring 1: Skeletons, packed clips, CPU pose blending, active-ragdoll pose sampling
│   ├── human/                    # Ring 1: Procedural humanoid reference figure and bind rig (ADR 0052)
│   ├── human_nav/                # Ring 1 (optional): Leads a figure of `human` along the ways of `nav`, and over its links (ADR 0082)
│   ├── ui/                       # Ring 1: Declarative 0-alloc UI DSL, 4-seat focus, stages, transforms, canvases, masks, controls, themes, tree dump
│   ├── text/                    # Ring 1: Rich-text markup, locales, seat prompts, line breaking, typewriter and glyph motion (ADR 0015)
│   ├── script/                   # Ring 1 (optional): Sandboxed TS/JS modding & coroutines via pure-Blood PsychoScript
│   ├── deck/                     # Ring 1 (dev only): The deck that `sausage dev` lays over the lower edge of a game: its bar, and the tape with events, costs and clocks (ADR 0107)
│   ├── edit/                     # Ring 1 (dev/editor only): Requests about a scene, sizes, picking, looks at a running one, and the panels of the editor; fly-cam and gizmos to come (ADR 0093)
│   ├── observe/                  # Ring 1: Game Tape, PNG/filmstrip compositor, visual/semantic diff, oracle harness
│   ├── bridge/                   # Ring 1: Dev/Test JSON-RPC bridge (step, inspect, snapshot/restore, capture, inject)
│   ├── client/                   # Ring 1: Typed Blood client to launch & drive games in tests/labs/tools
│   ├── look/                     # Ring 1: Sky, fog and camera effects as `.look.toml` files, presets, and going from one look to another (ADR 0045)
│   ├── save/                     # Ring 1: Save slots (checked container, backup recovery, migrations, write queue), OS storage paths, and slots in step with a store's cloud (ADR 0094)
│   ├── awards/                   # Ring 1 (optional): Achievements and stats: a ledger in the state, and a teller for the store (ADR 0094)
│   ├── assets/                   # Ring 1: A game's asset files: names, the cooked folder or the packs of a shipped program, and which of them are there now
│   ├── cook/                     # Ring 1: Incremental content-hashed asset & shader cooker (library + CLI)
│   └── cli/                      # Ring 1: The `sausage` front-door CLI + reusable game-CLI SDK
├── shaders/                      # Built-in WGSL shaders (shadow, forward/cel, ink, sky, ui, msdf, debug, tonemap)
├── vendor/                       # Pinned native sources/build scripts (SDL3, JoltPhysics, ENet, libsodium)
└── examples/                     # Minimal engine labs & stress tests
    ├── fireflies/                # A small whole game on the spine that `sausage new` gives (ADR 0083); a project of its own, not in workspace.blood
    ├── sandbox_audio/           # The mixer checked by its samples, and what it costs
    ├── native_backends/          # Jolt, ENet and SDL_GPU together in one headless binary
    ├── render_proof/             # The renderer with a game's own surface shaders, glass (`-- --glass`), a full frame (`-- --load`), batches (`-- --batches`, `-- --batch-bench`), what loading a scope costs a frame (`-- --scope-bench`, `-- --sound-bench FOLDER`) and an offscreen target
    ├── geo_proof/                # A place built by code with `geo`, on one sheet from six sides
    ├── sandbox_human/            # Character turntable, portrait and elbow deformation studies
    ├── sandbox_ragdoll/          # Articulated active-ragdoll lab + physics oracle
    ├── pack_finder/              # What the reader of `.patty` packs says of thousands of broken ones, for `packages/assets/vectors/find.ts` (ADR 0099)
    ├── nav_shapes/               # 6,216 ramps, stairs, bridges and walls and 1,000 heaps for `nav_bake`: who gets where, and how long a bake takes (ADR 0096)
    ├── sandbox_nav/              # A house on two floors where bodies find their way: doors, links, a swarm and overlays (ADR 0082); a project of its own, not in workspace.blood
    ├── sandbox_render_graph/     # Custom low-level `sausage_gpu` render-graph demo
    ├── sandbox_scene/            # Three rooms out of blueprints, edited while they are played (ADR 0081), and their ground, held against physics (ADR 0096), and a yard where scenes, ways, ground and files come in steps (ADR 0100); a project of its own, not in workspace.blood
    ├── sandbox_ui_seats/         # 4-seat split-screen + focus UI lab
    ├── sandbox_ui_stage/         # Stages, canvases, masks, controls and a theme, by the GPU and without one
    ├── sandbox_net_chaos/        # A small game kept in step: a host and three guests over `netlab.Chaos` at 100 ms RTT / 2% drop
    └── sandbox_netcode/          # A whole game over `netcode`: 8 machines, 22 figures, a lost guest and a rewind, over `netlab` and over ENet
```

### 4.2 A Consumer Game Repo (e.g., `precogg/my-game`)

```text
my-game/
├── sausage.toml                  # Game manifest: targets, cook manifests, shaders, labs, dev tools
├── sausage.lock                  # Pinned Blood + Sausage + native dep hashes
├── workspace.blood
├── sim/                          # Ring 0: Pure Blood game rules, AI, and stats (zero engine deps)
├── game/                         # Ring 1: Game presentation, camera, HUD, audio cues, net protocol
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

The CLI supports both the standard engine commands and game-specific development workflows while keeping development tooling out of production binaries:

### 5.1 Two Clean Layers: Universal `sausage` CLI + Optional Game `dev/` Commands

1. **Universal Engine CLI (`sausage`) — the Front Door**
   Written in pure Blood (`packages/cli`). Every verb (except streaming `dev`) supports `--json` (single JSON object on stdout; raw logs isolated) and deterministic exit codes (`0` ok, `1` game/test failure, `2` usage/manifest error, `3` toolchain/dep drift, `4` crash/timeout, `101` Blood trap).

   | Verb | Purpose |
   |---|---|
   | `sausage doctor` | Verifies Blood, Clang/CMake, Vulkan/GPU (or software fallback), and cached static libs. |
   | `sausage new <name>` | Scaffolds a three-ring project (`sim/`, `game/`, `app/`, `dev/`, `tests/`, `sausage.toml`) that is a small whole game: title, round, pause, results, options and a save (ADR 0083, `sausage guide spine`). |
   | `sausage cook` | Incrementally cooks what is in `assets/`. *(Built so far: textures, meshes and surface shaders, into `.sausage/assets/`; see [ADR 0017](decisions/0017-asset-files.md).)* |
   | `sausage edit discover\|inspect\|query\|pick` | Tells what a scene can be built with, all about one thing in it, what is in it by words, kind or place, and what is under a pixel, without a running game ([ADR 0093](decisions/0093-visual-editor.md)). |
   | `sausage edit look [SCENE] [OUT.png]` | Has the game that `sausage dev` plays draw its scene from any place, with boxes, markers, sockets, colliders and paths over it, through the game's own `editor/` package ([ADR 0093](decisions/0093-visual-editor.md)). |
   | `sausage edit place\|move\|set\|clear\|dup\|delete\|reparent\|batch\|undo\|redo` | Changes a scene in its text file, by the `doc_rev` of the last answer. Whatever stops it, the file has its old text or its new one, and one change can be taken back while later ones stay. With `--look OUT.png --frame affected` or `--wait`, the answer also says whether the running game has it, with a picture ([ADR 0093](decisions/0093-visual-editor.md)). |
   | `sausage pack plan` | Says which asset goes into which content pack, and by which rule. `inspect` and `diff` look into packs, and `sausage pack MOD_FOLDER` makes a mod ([ADR 0089](decisions/0089-content-packs-vfs-and-streaming.md)). |
   | `sausage check` | Cooks metadata if stale, runs `blood check`, verifies ring rules (no dev imports in `app`; `caps: []` and no `ffi` or `allow_ffi` in what `sausage dev` reloads, see [ADR 0099](decisions/0099-one-reader-of-packs.md); no `std.perf`, `std.sync` or `effort` in `sim/`, in the packages that `[targets] rules` names and in the game's own packages that these use, but in their tests, see [ADR 0100](decisions/0100-jobs-and-effort-budgeting.md)). In the engine's folder it says the same of Ring 0. |
   | `sausage build [--release]` | Builds the **clean ship binary** (`app/`) and its content packs beside it, `<name>.packs/`; `--single-file` puts them into it. On x86-64 the program is for x86-64-v3 (AVX2), whatever `BLOOD_CPU` says. Never links `bridge`, `observe` debug UI, or `dev/`. |
   | `sausage run [-- ...]` | Cooks + builds + launches the game. |
   | `sausage test [-k FILTER] [--tag T]` | Builds the **dev binary** (with 3-way build-hash stamp + `bridge`), sets `BLOOD_NO_VERDICT_CACHE=1` for integration tests, and runs all tests (Ring 0 pure + Ring 1 mock + native headless/rendered). |
   | `sausage dev` | *(Built so far: code reload, see [ADR 0008](decisions/0008-build-run-dev.md), textures, meshes and shaders in place, see [ADR 0017](decisions/0017-asset-files.md), and `sausage loop`, see [ADR 0010](decisions/0010-record-and-loop.md).)* Watches source/assets/shaders; hot-reloads data/shaders in place, or warm-restarts Blood code while snapshotting and restoring both Blood state *and* Jolt physics state over the bridge. |
   | `sausage lab <name> [args]` | Runs a game-registered lab/scenario through the dev binary (with `--headless`, `--ticks`, `--filmstrip`, `--debug-overlay`, `--tape`). |
   | `sausage editor` | `sausage dev` with the game's own `editor/` package open in its window; F4 opens and shuts it. The game stands still, and things of its scene are picked, moved and turned by mouse. Each change goes the way of `sausage edit` ([ADR 0093](decisions/0093-visual-editor.md)). Never linked into `app/`. |
   | `sausage say "WORDS"` | An agent's words in the bar of `sausage dev`, about a kept tick if it names one, with arrows, boxes and labels over the picture. `--wait` prints the reply. The runner holds the messages, `.sausage/dev/replies/` the replies, and `deck.Mark` is the one type for drawings. *(Built, see [ADR 0107](decisions/0107-dev-deck.md).)* |
   | `sausage dvr state\|diff\|timeline\|export` | Reads the running game's state by path, now or at a tick the DVR keeps, compares two such ticks, tells what was told in the kept ticks and what is in force at one, or saves what was just played as a take. F10 in the runner shows the same as a tree in the deck, and draws watched values as lanes of the tape ([ADR 0107](decisions/0107-dev-deck.md)). *(Built, see [ADR 0087](decisions/0087-decision-trace.md), [ADR 0085](decisions/0085-state-inspector.md) and [ADR 0020](decisions/0020-live-timeline-and-rolling-dvr.md).)* |
   | `sausage tape <inspect\|diff\|filmstrip>` | Queries a recorded Game Tape as text/JSON, diffs two runs, or renders a contact sheet from a tick window. |
   | `sausage x <verb> [args]` | Dispatches to a **game-owned CLI tool** declared in `sausage.toml` (compiled from `dev/`). *(Built, see [ADR 0042](decisions/0042-game-dev-commands-and-domain-tape-records.md).)* |
   | `sausage guide [topic]` | Prints concise, agent-readable reference topics (`json`, `rigs`, `render`, `ui`, `testing`, `tape`, `diagnostics`). |

2. **Game-Owned Dev CLI (`dev/` + `sausage_cli` SDK)**
   - Simple games need zero custom CLI code; `sausage` covers the full loop.
   - Games can build their own tools in `dev/` with `sausage_client`, `sausage_observe`, and `sausage_cli`. For example, `sausage x oracle --seed 731` runs a game-owned verification tool.
   - Because `dev/` is a separate workspace member from `app/`, **zero dev/lab/bridge/oracle code ever enters the production binary**.

### 5.2 The Dev Bridge & 3-Way Freshness
Sausage controls the main loop, which lets it keep a stable host while game code reloads.
- Only the dev binary links `sausage_bridge`. It activates strictly when launched with a private IPC token/socket (or in-process test harness).
- **3-way freshness check**: `sausage` hashes sources + lock + cooked manifest hash before build, verifies after build, and checks the handshake hash reported by the running binary (`stale_build` / `sources_changed` fails immediately).
- **Bridge capabilities**: `step_ticks(n)`, `inject_input(seat, state)`, `read_state(query)`, `snapshot_world()` / `restore_world(blob)`, `capture_png(opts)`, `capture_filmstrip(spec)`, `set_debug_overlay(flags)`, `dump_ui_tree()`, `drain_audio_probe()`, `drain_tape()`.
- **Fail-fast guarantees**: Any Blood trap, leaked linear/GPU/Jolt resource, or unexpected `NaN` immediately aborts the test with a self-contained **evidence bundle** under `build/evidence/<test>/` (`actual.png`, `contact_sheet.png`, `diff.png`, `tape.ndjson`, `ui_tree.json`, `audio_log.json`, `error.json`).

---

## 6. Subsystem Architecture

### 6.0 High-Level Composition: World Containers, Dual-Parity Blueprints & Editor Builds

Traditional engines conflate four distinct concerns into one `Node`/`GameObject`/`AActor` tree: authoring templates, spatial attachment, runtime memory layout, and execution order. Sausage decouples them cleanly while shipping one blessed vocabulary so the ecosystem never fragments:

#### 1. Standardized Entity & Spatial Containers (`sausage_world` — Ring 0)
To prevent every Sausage game and library from inventing incompatible entity IDs and arenas—without forcing pure ECS scheduling onto gameplay—Sausage provides a few simple, zero-magic, Ring 0 primitives:
- **`Handle<T>`**: Type-safe 64-bit generational handle (`index: u32, gen: u32`, `@derive(Copy, Eq)`). Eliminates raw `u32` ID collisions and dangling lookups.
- **`Pool<T>` (Generational SlotMap)**: O(1) insert/remove/lookup, cache-friendly dense iteration, zero allocations after reserve, trivially serializable for snapshots and replays.
- **`SparseMap<K, V>`**: Attach optional/sparse data to any `Handle<K>` without bloating core structs—giving games opt-in dynamic composition without archetype boilerplate or hidden system order.
- **`TransformGraph`**: Flat, depth-sorted contiguous arrays (`local`, `world`, `parent`, `socket`) for spatial attachment. One linear pass updates world transforms—no pointer-chasing OOP tree.
- **`Events<E>`**: A bounded log of what happened, which every reader reads once with an `EventCursor` of its own, and is told when it missed something or the state went back ([ADR 0077](decisions/0077-events-that-every-reader-hears-once.md)).
- **`SpatialGrid2D`**: Who is within a radius, or nearest, in an order that never varies. Made anew each tick from the positions ([ADR 0078](decisions/0078-a-state-machine-and-a-grid-for-neighbours.md)).
- **`Machine<S>`** (in `sausage_time`, as it needs a clock): The state something is in, since when, and edges that are true for one tick ([ADR 0078](decisions/0078-a-state-machine-and-a-grid-for-neighbours.md)).

Games with fixed domain structure use plain structs + `Pool<T>` + `TransformGraph` in one explicit tick loop. Entity-heavy games (RTS, roguelike, factory) compose `Pool<T>` + `SparseMap<K, V>` using the exact same handle vocabulary, so reusable engine and community libraries interoperate cleanly.

#### 2. Dual-Parity Blueprints & Scenes (`sausage_scene` — Ring 1, Optional)
*Decided in [ADR 0081](decisions/0081-blueprints-and-scenes.md). The structs, their text, the resolver, the transforms, the 3-way merge, cooking, live reload and the layouts out of Blender (`level.glb#scene`) are built. Bodies and areas out of them are `packages/scene_physics` ([ADR 0088](decisions/0088-scene-physics.md)).* Blueprints (prefabs/variants) and Scenes (spatial placements) are **pure, typed data**, never live runtime node trees:
- **Text-first, zero synthetic IDs**: `.bp.toml` (closed engine facets + schema-validated game `[data]`, linear `extends` + conflict-checked `traits`, declared `[params]`/`[variants.*]`, keyed `[parts.*]`, and cooked `.glb#sockets`) and `.scene.toml` (named `[placements.*]` and `[subscenes.*]`, transforms, and validated sparse overrides). Zero synthetic `ExtResource` IDs, zero `.uid`/`.meta` sidecars, clean Git merges, instant Tier 0 hot-reload via `InstanceKey` 3-way merge, and single-writer-per-file Blender pipelines (`kit.glb#Part` + read-only `level.glb#scene`).
- **Code-first parity (zero mandatory TOML)**: Blood code constructs and composes the **exact same** `Blueprint` / `Scene` structs whenever you are prototyping, writing tests, or generating procedural worlds—never forcing *"ugh, I have to write a `.toml` file just to stub this in."*
- **Lossless round-tripping & surgical editor patching**: Because code and text share one canonical schema, a procedurally built Blood scene or blueprint serializes directly to canonical `.scene.toml` / `.bp.toml` (`to_toml()`), while `sausage_edit` uses a comment-preserving surgical TOML patcher for gizmo edits.
- **Postel's Law validation**: `sausage cook` resolves composition and validates every `extends`, trait conflict, field name, socket, and asset reference with structured diagnostics (exact path, closest match, provenance chain, fix hint), emitting canonical JSON so ship binaries link zero TOML parser.

#### 3. General Navigation & Local Steering (`sausage_nav` — Ring 0, Optional)
*Decided in [ADR 0082](decisions/0082-navigation-and-pathfinding.md). Built so far: the shared contract, `NavGrid`, `FlowField`, `LayeredNavGrid`, HPA\*, `NavMesh` with its 2D builder and corridors, local steering, links with a watchdog for who is stuck, and `packages/human_nav`, which joins it with the figures of `packages/human`; neither of the two knows of the other. `examples/sandbox_nav` shows it. Figures walk steps of up to 0.15 m as plain ground, and step aside to give way ([ADR 0091](decisions/0091-steps-of-figures.md)). `packages/nav_bake` makes a `NavLevel` out of the solids of a 3D level, for code and for cookers: a `NavMesh`, and its doors as zones that `set_zone` opens and shuts by key. A `.scene.toml` with a table `[nav]` gets one for each body when it is cooked, `levels/yard.scene.toml#nav/person`, out of the colliders that physics gets, and in the same reload as the scene ([ADR 0096](decisions/0096-navmesh-from-3d-scenes.md)).* Pure-Blood, deterministic, zero-allocation (`@budget(max_heap_allocs: 0)`) pathfinding and local steering decoupled from `packages/human` and physics:
- **Shared Ring 0 contract** (`AgentProfile`, `AreaMask`/`AreaCosts`, caller-owned `QueryScratch`, `OffMeshLink`) over **`NavMesh`** (convex polygons + pre-wound portals + pure-Blood 2D/2.5D `geo` builder + hardened 3D-projected SSFA + `NavCorridor`), **`NavGrid`/`LayeredNavGrid`** (with `true_clearance` and chunk-perimeter HPA\*), and tiled byte-sized **`FlowField`** for large shared-goal swarms.
- **Layered local steering over `world.SpatialGrid2D`**: analytical 16-slot **`ContextSteer16`** (interest/danger rings with TTC/VO danger, inertia/turn-rate bias, hysteresis, and corridor clamping) plus lightweight **Predictive TTC separation** and an interruptible **Off-Mesh Traversal Link** state machine (`NavIntent` out, `NavAgentFeedback` with `actual_velocity` and `AgentRole` in).

#### 4. Work over Many Ticks (`sausage_jobs` — Ring 0, Optional)
*Decided in [ADR 0100](decisions/0100-jobs-and-effort-budgeting.md). Built so far: `core.Limit`, `packages/jobs`, `nav.PathCursor`, `scene_physics.SceneSpawnStepper`, and `packages/effort`, the budget of a frame for what is only seen and heard (Ring 1, Optional). `sausage guide jobs` shows how a game uses them.* A search, a level made by code or the thinking of 200 figures is cut into steps, and counts units of work, never time. So a tick does the same on every machine and in a replay:
- **`core.Limit`**: `Zero`, `AtMost(n)` or `Unlimited`, so that 0 never means "no limit".
- **`JobQueue<J>`**: jobs are plain data in the game's state, so a checkpoint has them half done. Four priorities, where waiting raises a job but never to `Critical`; one job for each key; and scopes that end all their jobs at once. A job that has begun always gets a last step to clean up. Nothing allocates after `new_with_root`, or after `ensure_room` in `on_reload`.
- **`WorkBudget`**: how many units and steps a tick may spend. A step that spends nothing is not asked again in the same tick, so no loop is endless.
- **`Cadence`**: who has their turn in this tick, for what need not run in each one.
- **`nav.PathCursor`**: a search over a `NavMesh`, some nodes in each tick. The cursor is in the state, and the memory of its search is not: a `ScratchPool` has it, and when it is lost the search is done again up to where it was. Any change of the mesh starts it over, and the third one ends it with the way to the nearest place it has reached.
- **`scene_physics.SceneSpawnStepper`**: the bodies of a scene over many ticks, while another is played. Until `commit` they are on no layer, so nothing meets or finds them, and `cancel` takes all of them back. Neither `nav` nor `scene_physics` depends on `jobs`.

Loading and other work for the picture is no part of the state, and may go by the clock. `packages/effort` gives it what the frame has left:
- **`EffortGovernor`** is in the game's show. Once for each picture it makes an `EffortFrame` with a budget of time, items and bytes, which shrinks when the game itself takes more of the frame. Stages such as `effort.ASSETS` share it: `enter` gives a slice, `leave` says what was done with it. One that got nothing done for some frames has its turn, one stage in a frame.
- **`EffortProfile`** has the numbers, for `Gameplay`, `Menu`, `Loading` and `Background`, or the game's own, in code or as TOML.
- **`AssetStore.pump(PumpLimit)`** uploads and has pipelines made as far as a slice goes, and never waits. A limit of zero asks nobody for anything. Only `finish_loading` waits.
- **`frame` in `[targets]`** names the function that does this. The program that ships calls it once for each picture, with `EffortClock.Wall`. `sausage dev` calls it as the end of every tick, with `CountOnly`: no clock decides anything then, so a tick loads the same live, in loops, on the timeline and in a replay.

#### 5. Game-Owned Editor Builds (`editor/` + `sausage_edit`)
Instead of shipping a monolithic one-size-fits-all GUI editor with split-brain serialization, Sausage makes it trivial for any game to have its own **tailored in-game editor build** (`sausage editor`) with zero impact on the production binary (`app/`):
- `editor/` links `game` + `sausage_ui` + **`sausage_edit`** (engine-provided editor building blocks: 3D translate/rotate/scale gizmos, ray-pick selection, fly/orbit camera, schema-driven property inspector, hot-reload watcher, and comment-preserving `.scene.toml`/`.bp.toml` persistence).
- Because the editor runs on the game's real renderer/lighting/physics and reads/writes the exact same canonical TOML files, humans nudging props with 3D gizmos, Blender exports, and AI agents editing text in Git all share one unified source of truth.

---

### 6.1 Two-Tier Rendering: `sausage_gpu` + `sausage_render`

```mermaid
flowchart TB
    GAME["Game Presentation"]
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
- **Shaders & Reflection**: WGSL (`.saus.wgsl`, [ADR 0035](decisions/0035-wgsl-shaders.md)) compiled by `bnaga`, in pure Blood, during `sausage cook` into SPIR-V (Vulkan), and on request also into Metal's language and, through Microsoft's DXC, into DXIL for Direct3D 12 ([ADR 0069](decisions/0069-shaders-for-direct3d-12-and-metal.md); neither driver is proven yet). Binding counts and uniform layouts come from shader reflection—never hand-duplicated in C structs.
- **Render Graph**: A frame is built as a small list of declarative passes (`PassDesc` declaring color/depth attachments, sampled textures, clear/load/store ops, viewport/scissor rects, and draw/compute commands). `sausage_gpu` validates pass edges, manages transitions, executes passes onto `SDL_GPU`, and supports **offscreen texture readback** (for PNG screenshots, contact sheets, and portrait baking).

What exists so far, and the limits, are in [ADR 0007](decisions/0007-gpu-and-render-as-built.md). Compute passes are still to come; DXIL and MSL are cooked but have not run on their drivers ([ADR 0069](decisions/0069-shaders-for-direct3d-12-and-metal.md)).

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
- **Kept Meshes and Poses** ([ADR 0047](decisions/0047-kept-meshes-and-poses-on-the-gpu.md)): solid meshes that do not move go to the GPU once, in parts with a mesh, a material and a range of distance. Each pane and shadow map draws the parts it can see. Figures among them play clips from a table of poses that is there too, each at its own moment. In a frame each mesh of a set can also have a move and numbers of its own, given in one call ([ADR 0060](decisions/0060-kept-meshes-values-of-a-frame-and-stretch.md)), and every mesh, kept or in the list, can be stretched along its own axes.
- **Glow and Shape Keys** ([ADR 0065](decisions/0065-vertex-glow-and-shape-keys.md)): a mesh can say that its fourth skin weight is how much of its color each vertex gives off, which the built-in surface adds after the light. A cooked mesh can keep named shape keys, whose moves stay on the GPU; the weights of all draws come with the frame in one call, behind its joints, and move a vertex before its bones do.
- **Zero Game-Specific Struct Fields**: `sausage_render` uses **generic Material + Instance Parameter Blocks** (four textures with a filter and a wrap mode each, twelve floats and flags per material, solid, see-through or adding light; four uints and four floats per instance). The driver game gives them its own meaning in `game/` and plugs in its own surface shaders.

### 6.2 Batched Articulated Physics: `sausage_jolt`

Uses a batched C ABI (1 capture call + 1 flush call per tick instead of thousands of per-object FFI crossings).

Shapes, layers, joints with motors, removal, casts and debug lines are built, see [ADR 0012](decisions/0012-articulated-physics.md). Hulls, meshes, height fields and kinematic bodies are built too, see [ADR 0040](decisions/0040-physics-shapes-kinematic-motion-and-colliders.md).

- **Shapes**: Box, Sphere, Capsule, Compound/Offset local shapes, Static mesh/heightfield.
- **Articulated Rigs & Constraints**:
  - 6DOF, Swing-Twist/Cone, and Hinge joints with angular limits, local body/joint offsets, and motor/drive parameters.
  - Collision layers, bitmasks, and per-pair collision exclusion tables for structural ragdoll exclusions and runtime collision changes.
  - Runtime mass scaling, sleep/wake control, damping, and world-space inverse inertia tensor capture (`BodyObs` includes local/world inertia or shape inertia support).
- **Rich Batched Capture & Queries**:
  - `capture(ids, out_obs)`: transforms, linear/angular velocity, inverse mass, contact summary, sleep flag.
  - `capture_contacts(out_contacts)`: detailed per-contact records (`body_a`, `body_b`, world point, normal, impulse magnitude) in a single batched buffer—replacing per-body contact polling.
  - `flush(cmds)`: central impulse, offset impulse (`r × J` torque), torque impulse, set velocity/spin, teleport (respecting exact drain-before-teleport semantics), layer/mass updates.
  - Queries: batched raycasts, sphere/capsule overlaps, swept shape casts.
- **Text Physics Rig Blueprints** *(built as `packages/rig`, see [ADR 0024](decisions/0024-figures-as-text-files.md))*: `.rig.toml` files with parts, shapes, masses, joints, limits, muscles and pairs that never touch, mirrored from one side, validated with Postel diagnostics, and swapped into a standing figure while the game runs. A figure follows a clip of `packages/anim` through `rig.PoseMap`, with an effort for each part ([ADR 0039](decisions/0039-gltf-cooking-and-anim-rig-bridge.md)).
- **Snapshot & Restore** *(built, see [ADR 0009](decisions/0009-physics-snapshots.md) and, for joints, [ADR 0012](decisions/0012-articulated-physics.md))*: Expose Jolt's `SaveState` / `RestoreState` through the shim for deterministic rollback/testing and `sausage dev` warm restart!

### 6.3 Skeletal Animation: `sausage_anim`

- Packed skeletons, 24/60 fps clips, root/gait stride metadata, and zero-alloc CPU pose blending/layering.
- Outputs both **GPU skinning matrices** (`JointMatrix[]`) and **physics target poses** (for active-ragdoll muscle drives in games like the driver game).
- Pure Blood (Ring 1): 100% unit-testable without GPU or physics.

### 6.4 Declarative Zero-Alloc UI: `sausage_ui`

- Trailing-block immediate/retained hybrid DSL (`v.anchor`, `v.pin_world`, `v.row`, `v.col`, `v.overlay`, `v.button`, `v.bar`, `v.text`, `v.image`).
- Pre-allocated arena buffers (`@budget(max_heap_allocs: 0)` steady state).
- Built-in **1–4 seat couch focus navigation** + mouse hover/click on seat 0: focus sets that several seats share (a place each, by order or by places), things one seat owns, modal dialogs that give each seat its focus back, and `ui.nav_step`, the same directions without drawing (ADR 0059).
- Text with an outline, a glow, a hard shadow or a text shader of the game's own from its `ui.Style`, in code and in themes; and things that go to their new place by themselves, keyed, coming in and leaving as copies nobody can press (ADR 0066).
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
- **Built** ([ADR 0058](decisions/0058-game-key-bindings-pad-makers-and-key-labels.md)): a game binds the first seat's keys and mouse buttons with `platform.Input.bind_keys`, before the frame and the tape; `SeatInput.family` names the maker of each seat's pad; `platform.key_label` tells what the player's layout prints on a key.
- **First-class Synthetic Input Service**: Tests, replays, and agent playtesters provide an `input.Scripted` or `input.Tape` layer with the exact same `Input` service contract—zero OS window focus or fake OS event hacks.

### 6.6 Observable Multi-Bus Audio: `sausage_audio`

**Built** in [ADR 0016](decisions/0016-audio-as-built.md), [ADR 0021](decisions/0021-sound-cues-and-synth.md) and [ADR 0050](decisions/0050-audio-bus-graph-dsp-and-streaming.md). The 48 kHz stereo mixer supports 64 resident voices, four listeners and eight concurrent streaming voices. The same mixer renders offline for sample tests.

- `platform.Audio` controls resident WAV/OGG playback, incremental Vorbis decode from compressed memory, push-PCM streams and sample-accurate scheduling. Device-clock observations stay out of simulation decisions.
- `sfx.Bank` binds named cues and snapshots to five standard buses and eleven Aux slots. A `.buses.toml` rack or typed `sfx.BusRack` defines the primary routes, parallel sends and DSP. A `.mix.toml` snapshot adjusts them without overriding player volume.
- `platform.AudioProbe` records calls for device-free tests. The runner exposes routes, meters and per-stream telemetry in `.sausage/dev/state.json`. Use `sausage guide audio` for audition commands and examples.

### 6.7 Networking & Prediction: `sausage_net` + `sausage_netcode`

Sausage splits networking into two layers: a transport that moves packets, and building blocks for host-authoritative state, inputs and seats on top of it. A game that needs another model uses the transport alone.

#### Layer 1: `sausage_net` (Transport — Ring 2) and `netlab` (Deterministic Chaos — Ring 1, dev only)
- Thin `ENet` UDP host/client service (`Net`) with reliable ordered, unreliable sequenced and unordered packets on channels, `receive` into the caller's buffer without allocating, peer lifecycle with `drop_peer`, MTU handling, and live RTT/jitter/loss telemetry.
- **`platform.Sockets`** *(built, [ADR 0074](decisions/0074-core-and-optional-modules.md))*: a game opens its own links and keeps their numbers in its state. Under `sausage dev` the sockets are in the steady host, so peers stay connected across a code reload.
- **`netlab.Chaos` Layer** *(built, [ADR 0062](decisions/0062-netlab-chaos-and-multi-peer-harness.md))*: `platform.Net` over an in-process `netlab.Network` on the caller's clock, with seeded RTT, jitter, packet drop %, duplication, and reordering per link and direction, disconnect and reconnect, and what ENet does with each datagram (retries, acknowledgements, sequencing, pings and timeouts). It lives in its own package, not in `net`, so that it never ships; ENet's loopback and Chaos pass one shared contract (`netlab.check_transport`). It replaces the transport and does not wrap a live socket.
- **`netlab.Lab`** *(built)*: steps a host and 1–15 guests in one test process and reports tracking error (mean/p95/max), event convergence and KB/s per link. Multi-peer chaos gates at 100 ms RTT and 2% loss run deterministically in-process under `sausage test`—no external network proxy scripts.
- **`steam.Relay` and `platform.Online`** *(built, [ADR 0068](decisions/0068-steamworks-shim.md))*: Steam Datagram Relay as another `platform.Net` layer, and lobbies, invitations, join requests and rich presence behind a store-neutral `platform.Online` service (`NullOnline` offline, `OnlineProbe` in tests). `libsteam_api` is loaded at run time, so a game without Steam needs nothing; the relay adds a small header so unreliable packets keep ENet's sequencing, and passes `netlab.check_transport` over a fake library.

#### Layer 2: `sausage_netcode` (Pure-Blood Building Blocks — Ring 1)
*Decided in [ADR 0079](decisions/0079-netcode.md). Built so far: every part below, the `Host` and `Guest` that join them, and `examples/sandbox_netcode`, which proves them with a host, 7 guests and 22 figures over `netlab` and over ENet. Under `sausage dev` a session outlives reloads, traps, loops and the timeline ([ADR 0086](decisions/0086-online-play-under-sausage-dev.md); `sausage guide online`).* The host is the authority. It ticks at 60 Hz and sends state at 30 Hz.
- **Rows and quantization**: a game describes its state as rows with a bounded range and precision for each number (a runtime schema, not `bind.Pack` on the wire). Schema, protocol and content hashes are compared when a guest joins, and a mismatch is a structured diagnostic.
- **Snapshots**: every packet stands alone and fits one datagram (at most 1180 bytes). Each row is a delta against what that guest has acknowledged, or is sent whole. A budget for each guest and a priority decide which rows go first.
- **Clock and inputs**: a guest runs ahead of the host by a measured lead. Each input packet repeats the last 4 commands, and presses are counters, so a lost packet costs no press.
- **Seats**: **Peer** (connection), **Seat** (a person) and **Actor** (what they control) are separate. `Seats` is part of the game's state, so a tape knows who played what. A seat is kept 60 s for a player whose connection dropped.
- **Drawing and correcting**: remote rows are interpolated, with a limit on extrapolation. A guest predicts only its own seat, and errors shrink smoothly. Guests need no physics.
- **Limits**: 72 KB/s of state for each guest and at most 7 guest machines. The host is trusted, the match ends when it leaves, and direct ENet play is not encrypted; matches with strangers go over Steam's relay.
- **Left out**: rollback, lockstep and moving a match to another host.
- **Observability**: a view of each part and counters in the performance report. *The host-against-guest diff of a lab's takes is built in `netlab.Lab.report` (ADR 0062).*

#### Beside it: `voice` (Optional — Ring 1, with `voice_native` in Ring 2)
*Phases 1 and 2 of [ADR 0075](decisions/0075-voice-comms.md) are built.* `voice_native` has the microphone and Opus, and only a game that names it links them. `voice.Session` runs beside `netcode` on channels 2 and 3 of the same link, and `voice.Beside` keeps the packets of the two apart. The host knows a talker by its connection, decides who has a radio channel, and sends voices only to those in earshot. Voices are mixed in Ring 1 into two streams at most. It is part of the show: nothing of it is in the state, on a take or in a view of what was said (`sausage guide voice`).

### 6.8 Incremental Asset Cooker: `sausage_cook`

*Built so far: PNG textures, cooked meshes, glTF models with their skeletons, clips and sockets ([ADR 0039](decisions/0039-gltf-cooking-and-anim-rig-bridge.md)), surface shaders, and WAV and OGG sounds, and where they go in a shipped program. See [ADR 0017](decisions/0017-asset-files.md). The rest of this section is the plan.*

- Uses a **content-hashed incremental pipeline** driven by text manifests (`sausage.toml` + asset manifests):
  - **Meshes & Rigs**: `.glb` → `.mesh` (vertex/index/skinning/bounds), `.anim` (skeleton + clips + gait metadata), `.physrig` (validated physics rig).
  - **Textures & Atlases**: `.png` → cooked texture/mipmap blobs or packed atlases.
  - **Fonts**: `.ttf`/`.otf` → MSDF atlas + metrics.
  - **Icons**: `.svg`/`.png` named in an `.icons.toml` → one color or MSDF sheet + metrics (built, [ADR 0044](decisions/0044-icon-sheets-turntables-and-baked-portraits.md)).
  - **Audio**: `.wav`/`.ogg` → normalized runtime audio assets.
  - **Shaders**: `.saus.wgsl` → SPIR-V behind a header with its resource counts.
- Supports **game-defined cooker hooks** for tasks such as assembling a character mesh cleanly via `dev/` without polluting core `sausage_cook`.
- Strict **Postel's Law diagnostics**: reports missing bones, mismatched UV channels, invalid shader bindings, or bad JSON paths with exact suggestions.

### 6.9 Observability, Game Tape & Oracles: `sausage_observe`

The centerpiece that makes Sausage uniquely agent-native:
- **Game Tape (`Tape` service)**: Structured ring-buffer and disk format (compact binary + lossless text/NDJSON exporter) recording per-tick inputs, physics/body summaries, contacts, UI snapshots, audio cues, and typed game events. Supports:
  - Live instant replay & film room scrubbing.
  - Agent post-mortem queries (`sausage tape inspect --play 3 --tick 142 --actor 7`).
  - *(Built: the state of the running game by path, live, at any kept tick and compared between two, for people with F10 and for agents with `sausage dvr state` and `sausage dvr diff`. It only reads, and leaves no trace in the simulation; see [ADR 0085](decisions/0085-state-inspector.md).)*
  - *(Built: what a tick hears from outside its input. A game keeps it with `platform.Keeper`, as bytes that the runner does not read; loops, the DVR, takes, crash takes and `sausage loop run` give it back, and a note in the runner's memory goes from one build to the next; see [ADR 0086](decisions/0086-online-play-under-sausage-dev.md). A session of `netcode` does it by itself.)*
  - *(Built: a decision trace. `observe.decide` tells who chose what, why and about whom, as an `observe.event` of a fixed form and without heap; F8, `sausage dvr timeline --actor 7 --at 412` and `sausage tape timeline` say what was in force at a tick. Ring 0 rules keep a `time.Machine`, and the game's Ring 1 part tells of its changes; see [ADR 0087](decisions/0087-decision-trace.md).)*
  - Run-to-run divergence hunting (`sausage tape diff A B` → first diverging tick & field, and `sausage loop run TAKE` for a take against the code there is now; built, see [ADR 0084](decisions/0084-headless-replay.md)).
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
  - The **Game Logic** (`sim` + `game`) compiles into a versioned dynamic library (`libgame_dev_<hash>.so` via Blood `--emit cdylib`).
  - Because `sim`/`game` only ever hold **opaque host IDs** (`MeshId`, `TextureId`, `BodyId`, `SoundId`, `Handle<T>`) and talk to the host through algebraic services (`Physics`, `Gpu`, `Audio`, `Net`, `Input`), every live GPU texture, Jolt body, audio buffer, and network socket **survives code reloads untouched**.
- **In `sausage build --release` (`app/`)**:
  - Host and game link **statically into a single zero-overhead native binary** with zero dynamic-library indirection.

#### The 4-Tier Automatic Reload Ladder
On every file edit (by you or an AI agent), `sausage dev` picks the fastest safe tier automatically:

| Tier | What Changed | Mechanism | State Preserved |
|---|---|---|---|
| **Tier 0: Data & Assets** | `.bp.toml`, `.scene.toml`, palettes, rigs, meshes, audio | Incremental `cook` → host swaps asset handle in place (~5–30 ms, zero compile). *Built for textures, meshes, sounds and figures.* | **100% live.** |
| **Tier 1: Shaders** | `.saus.wgsl` files | `bnaga` → `sausage_gpu` rebuilds affected pipelines; compile error keeps old shader live + shows exact diagnostic (~50–150 ms). *Built.* | **100% live.** |
| **Tier 2: Exact-Layout Code Swap** | Gameplay logic, AI, physics tuning, UI layout (same `GameState` schema) | Compile-time **`@derive(core.HotState)` structural layout hash matches** → fast binary handoff by `HotState.save` and `load` ([ADR 0101](decisions/0101-hot-state-save-and-load.md), <1 ms) across the `cdylib` boundary (zero cross-image allocator or static-string lifetime hazards!), then clean `dlclose(old)`. *(Why not a swap in place: see below the table.)* | **100% live** (exact frame, camera, physics). |
| **Tier 3: Migrating Code Swap** | **New feature added fields to `GameState`** (or renamed/removed fields) | Layout hash differs → old image exports `GameState` via `@derive(std.Json)` → new image imports it with **Postel's Law schema migration** (new fields initialize to their declared Blood defaults, removed fields drop cleanly with a log note, type-changed fields reset just that field with a warning) + calls `on_reload()` to load any newly referenced assets. | **~99% live!** Ask an agent for a brand-new feature while playtesting and watch it appear mid-play without closing the window. |

**Why Tier 2 copies the state, and does not swap in place.** Blood can do the latter: a host built with `--export-rt` keeps the state in a `std.hot` box, and each new library, built with `--emit dylib --state-type`, takes it over when the layout is the same. We looked at it with Blood 0.0.25 and stay with the copy:
- **There is little to gain.** A whole swap takes 0.2–0.3 ms and the build before it 0.2–1.3 s ([ADR 0005](decisions/0005-hot-reload-seam-as-built.md)).
- **Old libraries could not go.** They have to stay loaded for as long as the state may point at their constants. A copy points at nothing of theirs, so we unload them.
- **The copy is needed anyway,** for rollback, for loops and for takes.

Look at it again when a real game's state takes so long to copy that it shows beside the build.

#### Safety Net: Trap Firewall & Automatic Rollback
- Before every Tier 2/3 swap, the host retains the pre-swap `GameState` snapshot + Jolt `SaveState` + previous working `cdylib`.
- If a new build fails to compile, or **traps on its first reloaded tick** (`blood_cdylib_last_trap()`), the host catches it, **rolls back to the previous working library and snapshot**, says so in the bar below the picture ([ADR 0107](decisions/0107-dev-deck.md)), and streams the structured diagnostic over `sausage dev --jsonl` so an agent can immediately fix and re-trigger the reload—your playtest never crashes.

#### Clear "In-Bounds" Rules (Enforced by `sausage check`)
To make staying reload-safe obvious for both humans and agents:
1. One explicit root `GameState` struct with `@derive(std.Json, core.HotState)` (every field serializable with explicit defaults; no fixed-size arrays, see [ADR 0005](decisions/0005-hot-reload-seam-as-built.md)).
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
5. **Optional Host-Authoritative Netcode & Host/Guest Divergence Diffing** (`sausage_netcode`)

---

## 7. Phased Roadmap (Driver-Game-Led, Horizon-Aligned)

Each phase delivers general-purpose Sausage subsystems and proves them immediately against a concrete vertical slice of the driver game (plus a small standalone example in `sausage/examples/`).

### Phase 0 — Bootstrap `precogg/sausage`, Steady-Host Hot-Reload Seam & Agentic Core
- Initialize `precogg/sausage` workspace with strict Ring 0 / Ring 1 / Ring 2 separation (`core`, `world`, `scene`, `platform`, `gpu`, `render`, `jolt`, `sdl3`, `net`, `anim`, `ui`, `observe`, `bridge`, `client`, `cook`, `cli`).
- Bring up the static dependency build (`SDL3`, `JoltPhysics`, `ENet`) and the game-agnostic renderer, UI, and animation packages.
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
  2. **Active ragdoll proof** runs natively on Sausage and checks body and contact output with a tape diff and contact sheet.

### Phase 2 — Multi-Viewport Rendering, Rich UI & Multi-Seat Input
- **Renderer (`sausage_render`)**: Multi-viewport split-screen (1–4 panes + offscreen targets), instanced static meshes, decals/trails/particles/rings, skybox, custom game material/instance uniform blocks.
- **UI (`sausage_ui`)**: MSDF font cooking & rendering, textured icons/badges/portraits, scissor clipping, `dump_tree()` + visual hitbox overlay.
- **Input (`sausage_input`)**: 4-seat gamepads + split keyboards, hot-plug, text action maps, synthetic input service.
- **Proof Milestone:** **Local multiplayer game** with 1–4 couch seats, menus, a HUD, and replay at 60+ Hz, verified by headless scenario + filmstrip + allocation-budget tests.

### Phase 3 — Audio, Venues/Crowd, Online Net & Native Film Room
- **Audio (`sausage_audio`)**: Routable mixer, bus DSP, streaming, scheduled playback and headless probe. *Built in [ADR 0050](decisions/0050-audio-bus-graph-dsp-and-streaming.md).*
- **Networking (`sausage_net` + `sausage_netcode`)**: `net.Chaos` fault-injection layer, quantized/delta packing, seats, proxy prediction, host-vs-guest tape diff, and game-owned lobby transport.
- **Venues & Presentation**: Instanced stadium/crowd/props, offscreen portraits, replay wipes/post-FX.
- **Game Tape & Film Room**: Engine-native `sausage_tape` powering game replay tools and `sausage tape inspect/diff`.
- **Proof Milestone:** A complete networked game with lobbies, live play, and replay.

### Phase 4 — Horizon & Multi-Game Hardening
- Cross-platform builds & shaders: Windows x86-64 (DXIL / Vulkan) and macOS (MSL) via `bnaga`.
- Game-owned visual editor kit (`sausage_edit`: 3D gizmos, ray picking, inspector, comment-preserving TOML writer).
- Optional `sausage_script` integration wrapping pure-Blood PsychoScript for sandboxed mods, mutators, coroutine sequences, and live dev REPL.
- Stress-test the lower-level `sausage_gpu` render-graph API with a second game prototype (e.g., different art style / lighting / compute pass) to prove engine generality.
- Optional `sausage mcp` thin proxy over the same JSON-RPC bridge if agent ergonomics benefit from it.

---

## 8. Open Decisions to Settle Next (First ADRs in `precogg/sausage`)

1. ~~**Consumer Dependency Mechanics in Blood**~~ — **Settled in [ADR 0004](decisions/0004-consumer-dependencies-and-sync.md)**: 100% static linking for ship/console builds + incremental `sausage sync` into gitignored `.sausage/` (explicitly transitional for Blood sources as Blood's package manager matures; permanent cache for per-target static native archives).
2. ~~**Shader Authoring & Binding Convention**~~ — **Settled in [ADR 0007](decisions/0007-gpu-and-render-as-built.md)**: a game's shader is a surface that includes `shaders/surface.part.saus.wgsl`, and needs no C changes. Effects for text and for the 2D draw list include `text_fx` or `ui_fx` instead ([ADR 0015](decisions/0015-rich-text-prompts-and-i18n.md), [ADR 0036](decisions/0036-ui-stage-transforms-canvas-and-fx.md)).
3. **Physics Determinism & Precision Envelope**: Define the exact Jolt solver settings, fixed-step policy, and cross-machine tolerance contract for golden physics oracles.
4. **Game Tape Schema**: Choose the compact binary + NDJSON envelope for `sausage_tape` so engine channels (physics, UI, audio, net) and arbitrary game-specific event payloads compose cleanly without tight coupling.
