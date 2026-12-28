# Sausage (`precogg/sausage`)

**Blood Sausage** — a native game engine written in **Blood**, purpose-built for the agentic development era.

- **Blood all the way down**, with thin, static-linked, batched C/C++ shims (`SDL3` / `SDL_GPU`, `JoltPhysics`, `ENet`) isolated behind Blood's algebraic effect system (`service` / `layer` / `provide`).
- **Text-first & schema-first**: canonical `.bp.toml` / `.scene.toml` + dual-parity Blood code DSL, Postel's Law loaders with actionable diagnostics, zero opaque GUI state.
- **Headless observability & multimodal visuals**: built-in Game Tape, deterministic scenario stepping, PNG contact sheets / filmstrips, UI tree dumps, audio cue probes, and golden/mutation oracles.
- **4-tier live hot-reload & loop-tape**: steady platform host + reloadable game unit (`HotState` exact-layout swap + Postel `std.Json` migrating swap + trap-firewall rollback).

See [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) and [docs/decisions/](docs/decisions/README.md).

## Workspace Layout

```text
packages/
  core/       Ring 0: Math (V2, V3, Quat, Transform, Mat4, Color, Rect), rays and shapes, curves, Rng, FixedStep, Postel Diagnostics
  world/      Ring 0: Standardized Handle<T>, Pool<T> (SlotMap), SparseMap<K, V>, TransformGraph
  geo/        Ring 0: Meshes made by code (boxes, lathes, sweeps, tubes) as GSM2 bytes, 2D paths, gaps, scatter and placement
  nav/        Ring 0: Ways over grids of cells, also with floors above each other, or a mesh of polygons, for bodies of any width, and fields that lead many to one goal
  nav_bake/   Ring 0: Makes the mesh of nav out of a 3D level: boxes, hulls and triangles
  jobs/       Ring 0: Work that takes many ticks: a queue with priorities, keys and scopes, budgets in units of work, and turns for what need not run each tick
  platform/   Ring 1: Game-agnostic algebraic service contracts (Physics, Gpu, Render, Input, Window, Audio, Net, Tape)
  effort/     Ring 1: How much of a frame may go into work that can wait, such as loading, shared out among those who have some
  gpu/        Ring 1: Checked resources, cooked shaders and render graphs over `platform.Gpu`
  render/     Ring 1: The stylised renderer behind `platform.Render`; games add their own surface shaders
  ui/         Ring 1: Declarative 0-alloc UI DSL, 4-seat focus, stages, transforms, canvases, masks, controls and themes, JSON tree dump
  anim/       Ring 1: Skeletons, packed clips, CPU pose blending
  observe/    Ring 1: Game Tape, tape diffing, visual contact sheets / filmstrips, pixel diff heatmaps, oracles
  save/       Ring 1: Save slots with checksums, backups and migrations over `platform.SaveStore`, the OS storage paths, and slots kept in step with a store's cloud
  awards/     Ring 1: Achievements and stats as a ledger in the game's state, and what tells a store of them
  assets/     Ring 1: A game's asset files behind `platform.Assets`, in a folder or in the shipped program
  cook/       Ring 1, stays in the engine: cooks what changed in a game's assets/ (PNG, JPEG, glTF models, meshes, WGSL shaders)
  jolt/       Ring 2: JoltPhysics behind `platform.Physics`
  sdl3/       Ring 2: SDL3 window, input and SDL_GPU behind `platform.Input`, `platform.Window` and `platform.Gpu`
  audio/      Ring 2: a mixer over SDL3 behind `platform.Audio`, with WAV, OGG and an offline render
  net/        Ring 2: ENet UDP behind `platform.Net`, and `platform.Sockets` for a game that opens its own
  net_dev/    Ring 2, dev only: keeps those sockets open under `sausage dev` while the game's code reloads
  content/    Ring 1, optional: packs that a game asks for while it runs (`content.Delivery`), from a folder or from a store such as Steam, and the mods of that store
  content_dev/ Ring 1, dev only: a disk that goes wrong when a test says so (`content_dev.ContentChaos`), and a small shipped game
  netlab/     Ring 1, dev only: a seeded network inside a test (`netlab.Chaos`), and a host with its guests side by side
  voice/      Ring 1: Players who talk to each other, by radio or from where they stand, over the session's link
  voice_native/ Ring 2, optional: the microphone over SDL3 and speech over libopus, behind `voice.Mic` and `voice.Codec`
  voice_dev/  Ring 2, dev only: keeps both open under `sausage dev` while the game's code reloads
  host/       Ring 2, dev only: loads, swaps and rolls back game libraries (hot-reload)
  runner/     Ring 2, dev only: the window, GPU, physics, sound and input that `sausage dev` keeps alive
  guest/      Ring 2, dev only: those services inside a reloadable game library
  cli/        Ring 1: `sausage` front-door CLI (new, run, dev, build, cook, check, test, sync, doctor, guide, and `x` for a game's own tools)
  scene/      Ring 1: Blueprints and scenes, as text files or in code, and one flat list of things made from them
  scene_physics/ Ring 1: Bodies and areas out of that list, kept in line with edits of the files
  edit/       Ring 1 (Dev Only): What `sausage edit` tells of a scene, its things, their sizes and what is under a pixel, how it changes one, and a look at it as a game plays it
  human_nav/  Ring 1: Leads the figures of human along the ways of nav, up curbs, over rails and onto ledges
shaders/      Built-in shaders (WGSL), compiled into packages/render/src/shaders_gen.blood; surface, text_fx and ui_fx .part.saus.wgsl are for games
games/        ragball: ragdolls with jetpacks and a very big ball, a whole game made with `sausage new`
examples/     fireflies (a small whole game that shows how the parts go together: `sausage guide spine`), dev_proof (a game edited while `sausage dev` plays it), hot_reload (live code swap), native_backends (physics, network and GPU in one binary),
              sandbox_audio (the mixer by its numbers), render_proof (a game's own shader, a rendered texture in the UI),
              geo_proof (a place built by code with geo, from six sides),
              sandbox_render_graph (a look of its own on gpu alone), sandbox_ui_seats (four seats, one screen),
              sandbox_scene (rooms out of blueprints, edited while they are played),
              nav_shapes (thousands of ramps, stairs and heaps made into meshes for bodies),
              sandbox_nav (bodies that find their way through a house: doors, links, a swarm),
              sandbox_ui_stage (turned cards, canvases, masks, controls and a theme),
              sandbox_net_chaos (a host and three guests in step at a 100 ms round trip and 2 % loss),
              sandbox_netcode (a whole game over netcode: 8 machines, 22 figures, over netlab and over ENet),
              sandbox_voice (a made-up voice through Opus over a bad line, measured)
docs/         Architecture specification and ADRs
tools/        Pinned native dependency & shader build scripts (SDL3, JoltPhysics, ENet, libsodium, stb_vorbis; libopus when asked for)
```

## Quick Start

Install [Blood](https://github.com/anomalyco/blood#get-started) and put `blood` on your PATH. The workspace pins the compiler version.

```sh
# Once: build SDL3, JoltPhysics, ENet and libsodium into vendor/ (needs bun, cmake, ninja, gcc)
bun tools/build_deps.ts
# Only for a game with voice chat: libopus too
bun tools/build_deps.ts --with voice

# Once: Blood's own packages. Any blood from 0.0.19 on will do: it gets the version that workspace.blood names, and runs that.
blood pkg fetch

# Check & run all engine tests. Those of sdl3 and the examples render headless and need a Vulkan driver; Mesa's software one will do.
blood check
blood test
blood run examples/native_backends
blood run examples/render_proof
SDL_AUDIO_DRIVER=dummy blood run examples/sandbox_audio   # no sound

# The `sausage` command
blood build packages/cli -o build/sausage
export SAUSAGE_HOME="$PWD" PATH="$PWD/build:$PATH"
sausage doctor
sausage guide

# Play the included showcase game
(cd games/ragball && sausage run)
```

If Blood says that it ignores its cache directory, an older version made it writable for your group: `chmod go-w ~/.cache/blood ~/.cache/blood/toolchain`. [ARCHITECTURE.md, 3.1](docs/ARCHITECTURE.md#31-the-version-of-blood-and-how-to-raise-it) tells more of the version of Blood and how to raise it.

On Windows, `tools/build_deps.ts` needs LLVM (`clang-cl`) and the Visual Studio C++ tools instead of gcc. Build the command with `-o build/sausage.exe`. See [ADR 0034](docs/decisions/0034-windows-as-built.md).

## Make a Game

```sh
sausage new ../my_game && cd ../my_game
sausage guide spine       # what is in it: a title, a round, a pause, options and a save, and who owns what
sausage dev               # play; every edit you save reloads the code, and the game goes on where it was. The bar below says what it is doing; F1 collapses it
sausage loop record       # from another terminal, or F5 in the game: then `play` repeats it while you edit, `stop` ends it
sausage ask "Jump late"   # for agents: whoever plays shows it, and the agent gets the recording, repeating in the game
sausage say "It clips here" --arrow 0.6,0.4,0.5,0.5   # words and drawings for whoever plays; --wait gets the reply
sausage look              # a picture of the running game, in .sausage/dev/look.png, and a warning of surfaces that flicker
sausage request --hold {go:menu}   # hand the running game a request in its own words: hold, edit, step, look
sausage x                 # the game's own tools, from its dev/; `sausage x jump` runs one
sausage test
sausage build --release   # build/my_game, its assets in build/my_game.packs/, and the notices to hand out with both in build/licenses/
```

In a new git worktree, run `bun tools/build_deps.ts` too: it copies what the main checkout has built, and builds only what differs. After editing `packages/jolt/csrc`, run `bun tools/build_deps.ts --shim-only`. After editing `shaders/`, run `bun tools/build_shaders.ts`. A game's own shaders need no script: `sausage` cooks what is in the game's `assets/`.

`bun tools/test_changed.ts` tests only the packages that your change can reach. All of `blood test` runs once for a batch of merges. See [ADR 0056](docs/decisions/0056-testing-what-changed.md).

`bun tools/compat.ts` shows what was tested on which platform and is still up to date. `bun tools/compat.ts run` tests the rest on this machine. See [ADR 0054](docs/decisions/0054-compatibility-matrix.md). Among them are the packages with C code under the address sanitizer (`audio-asan`, `net-asan`, `jolt-asan`, `steam-asan`, `host-asan`, `sdl3-asan`), on Linux.

Run `blood cache prune --dry-run` to see how much space Blood can reclaim, including caches of removed worktrees.

## License

Sausage is dual-licensed under either of:

- Apache License, Version 2.0 ([LICENSE-APACHE](LICENSE-APACHE))
- MIT License ([LICENSE-MIT](LICENSE-MIT))

at your option.

Unless you explicitly state otherwise, any contribution intentionally submitted for inclusion in this repository by you, as defined in the Apache-2.0 license, shall be dual licensed as above, without any additional terms or conditions.

Third-party libraries, shaders, and fonts carry their own licenses; see [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
