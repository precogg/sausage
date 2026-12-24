# Sausage (`precogg/sausage`)

**Blood Sausage** — a native game engine written in **Blood**, purpose-built for the agentic development era.

- **Blood all the way down**, with thin, static-linked, batched C/C++ shims (`SDL3` / `SDL_GPU`, `JoltPhysics`, `ENet`) isolated behind Blood's algebraic effect system (`service` / `layer` / `provide`).
- **Text-first & schema-first**: canonical `.bp.toml` / `.scene.toml` + dual-parity Blood code DSL, Postel's Law loaders with actionable diagnostics, zero opaque GUI state.
- **Headless observability & multimodal visuals**: built-in Game Tape, deterministic scenario stepping, PNG contact sheets / filmstrips, UI tree dumps, audio cue probes, and golden/mutation oracles.
- **4-tier live hot-reload & loop-tape**: steady platform host + reloadable game unit (`bind.Pack` exact-layout swap + Postel `std.Json` migrating swap + trap-firewall rollback).

See [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) and [docs/decisions/](docs/decisions/README.md).

## Workspace Layout

```text
packages/
  core/       Ring 0: Math (V2, V3, Quat, Transform, Mat4, Color, Rect), rays and shapes, curves, Rng, FixedStep, Postel Diagnostics
  world/      Ring 0: Standardized Handle<T>, Pool<T> (SlotMap), SparseMap<K, V>, TransformGraph
  geo/        Ring 0: Meshes made by code (boxes, lathes, sweeps, tubes) as GSM2 bytes, 2D paths, gaps, scatter and placement
  platform/   Ring 1: Football-free algebraic service contracts (Physics, Gpu, Render, Input, Window, Audio, Net, Tape)
  gpu/        Ring 1: Checked resources, cooked shaders and render graphs over `platform.Gpu`
  render/     Ring 1: The stylised renderer behind `platform.Render`; games add their own surface shaders
  ui/         Ring 1: Declarative 0-alloc UI DSL, 4-seat focus, stages, transforms, canvases, masks, controls and themes, JSON tree dump
  anim/       Ring 1: Skeletons, packed clips, CPU pose blending
  observe/    Ring 1: Game Tape, tape diffing, visual contact sheets / filmstrips, pixel diff heatmaps, oracles
  save/       Ring 1: Save slots with checksums, backups and migrations over `platform.SaveStore`, and the OS storage paths
  assets/     Ring 1: A game's asset files behind `platform.Assets`, in a folder or in the shipped program
  cook/       Ring 1, stays in the engine: cooks what changed in a game's assets/ (PNG, JPEG, glTF models, meshes, WGSL shaders)
  jolt/       Ring 2: JoltPhysics behind `platform.Physics`
  sdl3/       Ring 2: SDL3 window, input and SDL_GPU behind `platform.Input`, `platform.Window` and `platform.Gpu`
  audio/      Ring 2: a mixer over SDL3 behind `platform.Audio`, with WAV, OGG and an offline render
  net/        Ring 2: ENet UDP behind `platform.Net`
  host/       Ring 2, dev only: loads, swaps and rolls back game libraries (hot-reload)
  runner/     Ring 2, dev only: the window, GPU, physics, sound and input that `sausage dev` keeps alive
  guest/      Ring 2, dev only: those services inside a reloadable game library
  cli/        Ring 1: `sausage` front-door CLI (new, run, dev, build, cook, check, test, sync, doctor, guide, and `x` for a game's own tools)
shaders/      Built-in shaders (WGSL), compiled into packages/render/src/shaders_gen.blood; surface, text_fx and ui_fx .part.saus.wgsl are for games
games/        ragball: ragdolls with jetpacks and a very big ball, a whole game made with `sausage new`
examples/     dev_proof (a game edited while `sausage dev` plays it), hot_reload (live code swap), native_backends (physics, network and GPU in one binary),
              sandbox_audio (the mixer by its numbers), render_proof (a game's own shader, a rendered texture in the UI),
              geo_proof (a place built by code with geo, from six sides),
              sandbox_render_graph (a look of its own on gpu alone), sandbox_ui_seats (four seats, one screen),
              sandbox_ui_stage (turned cards, canvases, masks, controls and a theme)
docs/         Architecture specification and ADRs
tools/        Pinned native dependency & shader build scripts (SDL3, JoltPhysics, ENet, stb_vorbis)
```

## Quick Start

```sh
# Once: build SDL3, JoltPhysics and ENet into vendor/ (needs bun, cmake, ninja, gcc)
bun tools/build_deps.ts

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
```

On Windows, `tools/build_deps.ts` needs LLVM (`clang-cl`) and the Visual Studio C++ tools instead of gcc. Build the command with `-o build/sausage.exe`. See [ADR 0034](docs/decisions/0034-windows-as-built.md).

## Make a Game

```sh
sausage new ../my_game && cd ../my_game
sausage dev               # play; every edit you save reloads the code, and the game goes on where it was
sausage loop record       # from another terminal, or F5 in the game: then `play` repeats it while you edit, `stop` ends it
sausage ask "Jump late"   # for agents: whoever plays shows it, and the agent gets the recording, repeating in the game
sausage look              # a picture of the running game, in .sausage/dev/look.png
sausage x                 # the game's own tools, from its dev/; `sausage x jump` runs one
sausage test
sausage build --release   # build/my_game, one file
```

After editing `packages/jolt/csrc`, run `bun tools/build_deps.ts --shim-only`. After editing `shaders/`, run `bun tools/build_shaders.ts`. A game's own shaders need no script: `sausage` cooks what is in the game's `assets/`.

`bun tools/test_changed.ts` tests only the packages that your change can reach, for the runs in between. See [ADR 0056](docs/decisions/0056-testing-what-changed.md).

`bun tools/compat.ts` shows what was tested on which platform and is still up to date. `bun tools/compat.ts run` tests the rest on this machine. See [ADR 0054](docs/decisions/0054-compatibility-matrix.md).
