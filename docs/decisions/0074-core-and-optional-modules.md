# ADR 0074: Core vs. Optional Engine Modules

- **Date:** 2026-12-24
- **Status:** Accepted in part. Built: phase 1 (Rule B) without `--only`, phase 2 (Rule C), and phase 3 for `net` and `voice_native` (Rule D), see [As Built](#as-built-phases-2-and-3-2026-12-25). Proposed: phase 4.
- **Amended by:** [ADR 0114](0114-web-stack.md) (updates package taxonomy with pure-Blood and browser ingredients, generalizes Rule D's `.sausage/dev/host` via `runner_core` for pluggable core backends, and reaffirms Rule E), [ADR 0116](0116-ui-primitives-controls-and-headless-probes.md) (adds Optional Ring 1 `packages/ui_kit` and Dev-only Ring 1 `packages/ui_probe`)
- **Builds on:** [ADR 0001](0001-three-ring-workspace-and-dependencies.md), [ADR 0004](0004-consumer-dependencies-and-sync.md), [ADR 0005](0005-hot-reload-seam-as-built.md), [ADR 0008](0008-build-run-dev.md), [ADR 0050](0050-audio-bus-graph-dsp-and-streaming.md)

## Context

Sausage already separates subsystems into individual Blood packages across the Three Rings (`core`, `world`, `time`, `geo`, `render`, `jolt`, `audio`, `net`, `human`, `sfx`, `vfx`, `ui`, `text`, etc.), and Blood only compiles and links packages a consumer lists in `package.blood`. For example, `games/ragball` links zero networking code today.

However, as Sausage adds higher-level or genre-specific capabilities—such as multiplayer voice comms ([ADR 0075](0075-voice-comms.md)), scripting, or alternative render/physics stacks—four current coupling points push the engine toward a monolith if left unaddressed:

1. **Every native dependency builds unconditionally.** `tools/build_deps.ts` compiles and stages `SDL`, `JoltPhysics`, `enet`, and `stb_vorbis` for every checkout, regardless of whether a game uses physics, networking, or future native libraries such as `libopus`.
2. **`sausage sync` stages every package in `packages/`.** [packages/cli/src/sync.blood](../../packages/cli/src/sync.blood) copies every engine package (except `cli` and `cook`) into `.sausage/packages/` and links every `vendor/` folder, even for packages the game never imports.
3. **`packages/platform` risks becoming a catch-all hub.** Putting every optional subsystem's service contract in `packages/platform` forces unrelated packages and the `runner`/`guest` ABI table to churn whenever an optional capability is added.
4. **`packages/runner` statically links a fixed Ring 2 set.** Today [packages/runner/package.blood](../../packages/runner/package.blood) hardwires `host`, `jolt`, `sdl3`, and `audio` (and omits `net`). Adding `net`, `voice_native`, or future native backends directly to `runner` would bloat every game's dev runner and pull in unwanted native libraries and OS permissions (e.g., microphone usage).

We want Sausage to remain **one monorepo** (avoiding multi-repo version skew while Blood's package manager matures per [ADR 0004](0004-consumer-dependencies-and-sync.md)) while making the **core vs. optional module boundary explicit, compiler-enforced, and pay-for-what-you-use** across build deps, staging, ship binaries, and `sausage dev`.

## Decision

Formalize Sausage's packages into three clear tiers—**Core**, **Optional Engine Modules**, and **Dev/Tooling**—and establish four architectural rules that keep optional modules strictly opt-in.

### 1. Package Taxonomy

| Tier | Ring 0 (Pure Data) | Ring 1 (Services & Kits, zero FFI) | Ring 2 (Native Backends, `allow_ffi`) |
|---|---|---|---|
| **Core Spine** | `core`, `world`, `time` | `platform`, `gpu`, `assets`*, `save`, `observe` | `sdl3` |
| **Optional — 3D & Presentation** | `geo` | `render`, `look`, `vfx`, `camera`, `anim`, `rig`, `human`, `human_nav` ([ADR 0082](0082-navigation-and-pathfinding.md)) | — |
| **Optional — Physics** | — | `scene_physics` ([ADR 0088](0088-scene-physics.md)), `physics_box3d` *(future Ring 1 API)* | `jolt` (`JoltPhysics`), `box3d` (`erincatto/box3d`, *future*) |
| **Optional — Audio & Feel** | — | `sfx`, `fx` | `audio` (`SDL3` + `stb_vorbis`) |
| **Optional — UI & Input** | — | `text`, `ui`, `input`, `input_ui`, `options`, `options_ui` | — |
| **Optional — Networking & Comms** | — | `netcode` *(planned)*, `voice` ([ADR 0075](0075-voice-comms.md)) | `net` (`enet`), `voice_native` (`SDL3` + `libopus`) |
| **Optional — Scripting & Authoring** | — | `script` *(planned)*, `edit` *(dev/editor only)* | — |
| **Dev / CLI Only** *(never shipped)* | — | `cli`, `cook`, `netlab` | `host`, `guest`, `runner`, `net_dev` |

*\*Hygiene note:* `packages/assets` currently imports `anim`, `render`, and `rig` for its typed scope loader, and `packages/sdl3` imports `assets` and `save`. That is acceptable while 3D games are the primary target; if headless servers or 2D-only games need a minimal `sdl3` without `render`/`rig`/`anim`, split raw file/pack loading (`assets_core`) from typed 3D loaders (`assets`) as a non-breaking cleanup.

### 2. Four Modularity Rules

#### Rule A: Optional Modules Own Their Own Ring 1 Services
- `packages/platform` holds the stable baseline contracts (`Gpu`, `Render`, `Physics`, `Input`, `Audio`, `Window`, `Haptics`, `SaveStore`, `Assets`, `AssetLoader`, `Telemetry`, `Net`).
- New optional subsystems (such as `voice` in [ADR 0075](0075-voice-comms.md), or future `script`, lobbies, platform SDKs) **define their own Ring 1 `service` contracts and deterministic test probes inside their own Ring 1 package** (e.g. `voice.Mic`, `voice.Codec`, `voice.MicProbe`).
- Their matching Ring 2 backend (`packages/voice_native`) depends on `packages/voice` (not the other way around) and provides `Live` layers.
- Games that do not depend on `voice` never see its types, never link `voice_native`, never build `libopus`, and never request OS microphone permissions.

#### Rule B: Opt-In Native Dependencies in `tools/build_deps.ts`
Classify pinned native libraries into **default** vs. **optional** profiles in [tools/build_deps.ts](../../tools/build_deps.ts):

| Dep | Used by | Profile |
|---|---|---|
| `SDL` | `sdl3`, `audio`, `voice_native` | `core` (always built by default) |
| `JoltPhysics` + `jolt_shim` | `jolt` | `default` (built by default; skippable with `--only core`) |
| `box3d` *(future)* | `box3d` | `optional` (`--with box3d` or `--all`) |
| `stb_vorbis` | `audio` | `default` |
| `enet` | `net` | `default` |
| `opus` | `voice_native` | `optional` (`--with voice` or `--all`) |

- Running `bun tools/build_deps.ts` with no flags continues to build `core` + `default` so existing engine workflows and CI stay unchanged.
- `bun tools/build_deps.ts --with voice` (or `--all`) fetches, builds, and stages optional native archives using the exact same content-hashed `step()` / `stage()` cache.
- `sausage doctor` and `sausage check` only require native archives for Ring 2 packages the current game actually depends on, emitting a targeted fix hint (e.g., `run: bun tools/build_deps.ts --with voice`) when an optional archive is missing.

#### Rule C: `package.blood` as the Single Source of Truth & Transitive `sausage sync`
A game's own `package.blood` manifests (`sim/`, `game/`, `app/`, `dev/`, `tests/`) are the **sole source of truth** for which engine packages it uses—no duplicate `modules = [...]` list in `sausage.toml` that can drift out of sync.

- **Transitive staging (`sausage sync`):** Instead of blindly copying every folder in `packages/`, `sausage sync` reads the `Dep` entries pointing at `.sausage/packages/*` across the consumer workspace's own `package.blood` files, walks `<engine_root>/packages/*/package.blood` to compute the exact transitive closure (plus `runner`/`host`/`guest` for `sausage dev`), and stages only those packages.
- **No accidental native pulls:** Optional Ring 2 packages (such as `voice_native`) are staged only when the game's workspace actually depends on them.
- **Actionable diagnostics (`sausage check` / `sausage sync`):**
  - Unknown `.sausage/packages/<name>` reference → `sync.unknown_package` with `did_you_mean` from `<engine_root>/packages/`.
  - Missing native archive for a used Ring 2 package → `doctor.missing_archive` with the exact build command (`bun tools/build_deps.ts --with voice`).
  - Ring 1 optional module referenced in `game/` without a matching Ring 2 backend in `app/` (e.g., `voice` without `voice_native`) → warning/diagnostic explaining what to wire in `app/` (or acknowledging a custom provider).
  - `allow_ffi: true` anywhere outside `app/` or `dev/` → rejected as before.

#### Rule D: Extension Seam for Optional Ring 2 Services in `sausage dev`
State that must survive `sausage dev` cdylib hot-reload—such as an open ENet socket (`net`) or an active microphone stream and Opus encoder (`voice_native`)—must live in the steady dev host rather than inside the reloadable game library.

Rather than statically linking every optional Ring 2 package into `packages/runner` forever:

1. **Extension registry on the runner ABI table:** Add one generic lookup slot to the runner/guest table (`sausage_runner_ext(ctx: u64, name: [u8], abi: u32) -> u64`), returning an opaque pointer to a module-owned C function table (or `0` when that module is not mounted in the host). Core services (`Render`, `Physics`, `Audio`, `Input`, `Window`, `Haptics`, `Assets`, `Telemetry`) keep their fast direct table slots unchanged.
2. **Stock `runner` for the common case:** When the workspace's `package.blood` closure uses only the stock core host set (`sdl3`, `jolt`, `audio`), `sausage dev` runs stock `packages/runner` with zero extra build steps.
3. **Generated dev host derived automatically:** When the workspace's `package.blood` closure includes optional stateful Ring 2 modules (e.g., `net`, `voice_native`), `sausage dev` automatically generates a thin `.sausage/dev/host` entry package alongside `.sausage/dev/glue` ([glue.blood](../../packages/cli/src/glue.blood)) that mounts each detected module's host adapter (`net.register_host`, `voice_native.register_host`) with `runner` and provides the matching guest layers (`net.Guest`, `voice.Guest`) inside `glue.blood`.
4. **Clean fallback:** Optional Ring 1 packages with no persistent host state need no runner extension at all; they simply compile into the reloadable game library as usual.

#### Rule E: Honest Interfaces Over Leaky Universal Abstractions
When Sausage supports multiple interchangeable backends in the same domain (for example, `jolt` and a future `box3d` integration using [`erincatto/box3d`](https://github.com/erincatto/box3d)), **do not force a lowest-common-denominator mega-abstraction that silently ignores unsupported fields or hides solver semantics.**

Instead, use a **two-layer split**:
1. **Narrow common contract only where semantics truly match:** Small cross-cutting engine kits that need only universal operations (such as `packages/camera` ray/sphere occlusion casts, or basic body observation) can target a narrow shared service (`platform.Physics` or a small query subset) that any physics backend implements honestly.
2. **Similar-but-honestly-different module interfaces where details matter:** Each backend (e.g., `jolt` vs. `box3d`) follows the same Sausage idioms—batched `@repr(C)` capture/flush, `core.V3`/`Quat`, Ring 1 service + deterministic probe, `@budget(max_heap_allocs: 0)`—**while keeping its own typed structs and methods wherever solver/joint/tuning semantics genuinely differ** (e.g., Box3D's soft-step sub-stepping and spring hertz/damping vs. Jolt's articulated motor drives and binary `SaveState`).
3. **Compile-time swap friction is a feature:** When a game swaps `jolt` for `box3d`, every place that relies on an engine-specific joint, motor, or solver parameter should **turn red at compile time** so the developer (or agent) squares each real behavioral difference explicitly instead of chasing silent runtime divergence or no-op parameters.

## Rollout Plan

| Phase | Deliverable | State |
|---|---|---|
| 1 | Add optional dep profiles (`--with`, `--only`, `--all`) to `tools/build_deps.ts` and archive-presence checks scoped to used Ring 2 packages in `sausage doctor`/`check`. | **Built** with `opus` ([ADR 0075](0075-voice-comms.md)): `--with` and `--all`. `--only` is not: nobody asked for it yet. |
| 2 | Update `packages/cli/src/sync.blood` to compute and stage the transitive closure of `.sausage/packages/*` referenced by the consumer workspace's `package.blood` manifests, with Postel diagnostics for unknown names and missing archives. | **Built**, without the warning for a missing backend in `app/`. |
| 3 | Add `sausage_runner_ext` lookup slot to `packages/runner` + `packages/guest` and auto-generated `.sausage/dev/host` wiring in `packages/cli/src/glue.blood`, proving it first with `net` and then with `voice_native` ([ADR 0075](0075-voice-comms.md)). | **Built for `net` and `voice_native`.** `steam` is not. |
| 4 | *(As needed)* Split `packages/assets` raw storage/packing from 3D typed loaders (`render`/`anim`/`rig`) so headless servers and 2D games can depend on `sdl3`/`assets` without pulling 3D packages. | **Not built.** |

## As Built: Phases 2 and 3 (2026-12-25)

Where this section and the decision above differ, this section is what the code does.

### Sync (Rule C)
1. **The closure starts at the packages in the workspace.** `sausage sync` reads the `package.blood` of each workspace member that is not under `.sausage/`, and `packages/cli/src/closure.blood` follows the engine's manifests from there. `runner` and `guest` are always added, and bring `host`, `jolt`, `sdl3` and `audio`.
2. **`test_deps` count, those of engine packages too.** Blood 0.0.19 refuses a workspace in which any of them does not resolve. So `net` also brings `netlab`, which nothing builds and `sausage check` still refuses in what ships.
3. **`.sausage/staged` lists what sync has made.** Only a folder on that list is ever removed, and never a link. A project from before the list falls back to its `sausage.lock`.
4. **`sausage dev` syncs before each build, and then only adds.** A dependency written while the game plays is staged. Nothing under the running game changes or goes until the next whole sync.
5. **An unknown name is `sync.unknown_package`,** and nothing is touched.
6. **A missing archive keeps its code `build.missing_archives`,** not `doctor.missing_archive`: `sausage check` and `build` had it already. Sync gives it as a warning, for the packages that the game's own manifests reach. `sausage dev` refuses with it before the build.
7. **Not built:** the warning for a Ring 1 module without a backend in `app/`. No such pair exists yet, and Blood already refuses an `app/` that leaves a service unprovided.

### The seam (Rule D)
1. **One slot, `ext(ctx, name, abi)`, and API version 31.** It gives the address of the module's table. Each table begins with a `SausageExt` ([sausage_api.h](../../packages/guest/csrc/sausage_api.h)): `size`, `abi`, `frame`, `view` and `problem`. The runner knows no more of a module than that, so another module changes neither the runner's table nor its version.
   - `frame` runs once a frame, also while the game is paused or a trap has stopped it.
   - `view` is the module's JSON under `modules` in `.sausage/dev/state.json`.
   - `problem` is a `core.Diagnostic`, printed as the runner's own are.
2. **A refusal has a reason.** The slot returns 0 for a module that is not there and for another `abi`, and the library then refuses to load. The runner puts `dev.module_not_mounted` or `dev.module_abi` in the reload report, with the names or numbers of both sides, and "restart `sausage dev`" as the fix. The build before goes on.
3. **The module's two ends are in a package of their own, `packages/net_dev`,** not in `net` (`net.register_host`, `net.Guest`). `net` ships, and what is for development must not ([ADR 0062](0062-netlab-chaos-and-multi-peer-harness.md) made the same choice for `netlab`). Sync stages `net_dev` with `net`, and `sausage check` refuses it in what ships.
4. **The generated `main` names the native services itself.** Blood lets only a `main` provide them. So `.sausage/dev/host` depends on `runner`, `host`, `sdl3`, `jolt`, `audio` and the adapters, and calls `runner.run_with([...])`. The stock `runner.main` is the same call with an empty list.
5. **A game without such a module has no `.sausage/dev/host`,** and `sausage dev` builds `runner.main` as before. A whole sync brings the generated packages up to date or takes them away, because Blood checks them with the rest of the workspace.
6. **To add a module:** write a package like `net_dev` (`Host.table`, `Table`, `bind_guest`, its layers), and add one line to `known_modules` in [modules.blood](../../packages/cli/src/modules.blood) and its name to `dev_in_ship`. If its library is optional, `library` in that line is its name for `--with`.

### Optional libraries (Rule B)
1. **`OPTIONAL` in [build_deps.ts](../../tools/build_deps.ts) is the list.** Each line has a name for `--with` and the function that builds and stages it, with the same cache as the rest. An unknown name is refused with those that there are.
2. **Its sources are checked** ([sources.ts](../../tools/lib/sources.ts)): the folder has to be at the pinned commit and unchanged.
3. **A missing one is `build.missing_archives`** with `bun tools/build_deps.ts --with NAME`, only for a game that uses the package.
4. **A package with an optional library has no `test`.** Blood links a package for its tests, and `blood test` has to run for those who did not build it. Such a package proves itself with scripts and examples.
5. **Its licence is staged with it,** as the next section says.

### Licences
A game has code of others in it, and most of it asks that a notice comes along. `sausage build` writes those of what this game links into `licenses/` beside the program, from [licenses.blood](../../packages/cli/src/licenses.blood). `sausage guide licenses` says what each file is and asks for. This is about the files being there, and not legal advice. A lawyer reads the list before the first public release (decided 2026-12-25 by the user).

1. **Three places:** `licenses/` of the game, `licenses/` of a package (code of others in our own source, in the repository) and `vendor/licenses/` of a package (what it links, staged by `build_deps.ts`). A package from elsewhere (`.Git`) ships the LICENSE, NOTICE or COPYING at its top.
2. **A library without its licence stops the build:** `build.missing_license`, before anything is cooked or compiled. No list says which there must be: each archive in `vendor/lib/` and each file of C in `vendor/include/` needs a text of its name, so a new library cannot be forgotten. An archive called `*_shim` is our own code.
3. **The texts come from the pinned sources** ([licenses.ts](../../tools/lib/licenses.ts)), with a stamp of their own, so that an install from before gets them without a new build of the library. For SDL that is also what its own licence leaves out: its source is searched for the notices of others (hidapi, yuv2rgb, stb_image, FDLIBM, Wayland's protocols and more), so a new pin brings its own.
4. **What else was found to ship:**

   | What | Where its text is |
   |---|---|
   | libstdc++ and libgcc, linked into Linux games with Jolt | `tools/licenses/gcc-runtime.txt`, as they come from the compiler and not from a pin |
   | Blood's standard library, and its packages such as `toml` and `lz4` | `packages/core/licenses/blood.txt`: the three texts of its toolchain. A test compares its version with the Blood in use |
   | The renderer's shaders after FSR 1 and FXAA 3.11, and its curves with the numbers of Godot and Baking Lab | `packages/render/licenses/` |
   | `core.Rng`, after PCG | `packages/core/licenses/pcg.txt` |

   The font of `sausage dev` does not ship. The pictures and sounds of a new game are made by `tools/make_template_assets.ts`, and nothing names a source for the 5x7 letters of `packages/ui`.
5. **Every way to hand out a game takes them along.** `sausage build` writes them beside the program and its packs, with `--single-file` too, and before the program, so that it is never there without them. `sausage pack plan` lists them, in `licenses` with `--json`, and a missing one is a problem there too. What comes to write a depot or an installer calls `project_licenses` and `ship_licenses`.
6. **Steam's library is Valve's** and is not in this repository, so there is no text for it. The guide sends the game's maker to the agreement of the SDK.

**Limits.** Nothing is taken out of `licenses/`: after a game drops a library, its text stays in an old `build/` until somebody deletes it. Only files at the top of a `licenses/` folder count. Works that the engine follows by their formulas alone (GTAO, Khronos PBR Neutral, SplitMix64) have no text. A program that is moved without the folder has no notices in it, and a pack that is delivered later brings none of its own: the game's `licenses/` has those for all packs. Archives for Windows and macOS are named by the same rule, which only Linux has run.

### Sockets for games
A game in Ring 1 cannot open a `net.Endpoint`, and a pointer must not be in the state. So `platform.Sockets` opens links, and the state holds a `platform.LinkId`, a number that is never used twice in a run. `platform.NetOver(link)` is `platform.Net` over one. `net.Sockets` is the layer for `app/`, `net_dev.Sockets` the one under `sausage dev`, and `platform.NullSockets` has no network. It is in `platform` beside `Net`, which Rule A lists there. `on_reload` and `tick` may need it; `draw` may not.

### Proof
`blood run examples/dev_proof -- --net` is the ENet client of a game under `sausage dev`. Over one connection, with the same peer id and with no connect or disconnect after the first, it exchanges packets before and after new code, a new field in the state, and a trap with its fix. While the trap holds the game, its packet is acknowledged. The same run shows `dev.module_not_mounted`, and that the generated package comes and goes. `dev.module_abi` is proven by a test in `packages/runner` only.

The three calls of [ADR 0079](0079-netcode.md) raised the `abi` of `net`'s table to 2. The same run has them: the game hears with `receive`, answers with `send_unordered` after a reload, and at the end its third build drops a peer that joined under the first and takes another over the same socket.

### Limits
- **Links are not state.** A loop, the timeline and a trap neither close nor open one, and ticks that run again neither send nor hear (since [ADR 0086](0086-online-play-under-sausage-dev.md)). A link opened after the checkpoint that a trap goes back to is still open, but the state has forgotten it: `platform.Sockets.links()` finds it. A link that the state remembers and that is closed gives the warning `net.unknown_link`.
- **A restart of `sausage dev` closes the sockets.** So does a module added while the game plays, as that needs a restart.
- **At most 64 links** are open at once (`net.too_many_links`).
- **`sausage tape video` does not run `frame`,** so a link there is served only when the game polls it.
- **Only Linux has run it.**

## Alternatives Considered

- **Explicit `[engine].modules = [...]` list in `sausage.toml`:** Duplicates dependency information already declared in `package.blood`, inviting drift where a game adds a package to `package.blood` and forgets to repeat it in `sausage.toml`. Inferring directly from `package.blood` preserves a single source of truth and matches Blood's capability-explicit manifest model.
- **Split optional subsystems into separate Git repositories now:** Premature. Per [ADR 0004](0004-consumer-dependencies-and-sync.md), Blood `0.0.19` does not yet support multi-package `.Git` dependencies with native static archives. Separate repos would add version-skew and CI friction without improving binary size over opt-in monorepo packages.
- **Link every optional backend (`net`, `voice_native`, etc.) directly into `packages/runner`:** Simpler short term, but forces every Sausage developer and CI job to compile `libopus` (and every future native dep), triggers unwanted OS privacy checks (e.g., mic permissions on macOS), and does not scale to third-party or game-specific native backends.
- **Put every optional service contract into `packages/platform`:** Couples unrelated packages to every new feature and forces `SAUSAGE_API_VERSION` bumps even for games that never touch the feature.

## Consequences

- Engine packages stay in one repo with atomic refactors and unified `blood test`, while games pay only for the packages and native libraries they actually use.
- New subsystems like `voice` ([ADR 0075](0075-voice-comms.md)) have a clear template: Ring 1 package owns its service + deterministic probes + logic; optional Ring 2 package owns FFI + static archive; `sausage dev` mounts it only when opted in.
- Existing projects (`games/ragball`, `examples/*`) require zero manifest changes.
