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
  core/       Ring 0: Math (V2, V3, Quat, Transform, Color, Rect, Insets), FixedStep, Postel Diagnostics
  world/      Ring 0: Standardized Handle<T>, Pool<T> (SlotMap), SparseMap<K, V>, TransformGraph
  platform/   Ring 1: Football-free algebraic service contracts (Physics, Gpu, Input, Audio, Net, Tape)
  ui/         Ring 1: Declarative 0-alloc UI DSL, 4-seat focus, world pins, JSON tree dump
  anim/       Ring 1: Skeletons, packed clips, CPU pose blending
  observe/    Ring 1: Game Tape, tape diffing, visual contact sheets / filmstrips, pixel diff heatmaps, oracles
  host/       Ring 2, dev only: loads, swaps and rolls back game libraries (hot-reload)
  cli/        Ring 1: `sausage` front-door CLI (doctor, check, test, new, guide, --json)
docs/         Architecture specification and ADRs
tools/        Pinned native dependency & shader build scripts (SDL3, JoltPhysics, ENet, SDL_shadercross)
```

## Quick Start

```sh
# Check & run all Ring 0 / Ring 1 engine tests
blood check
blood test

# Build and run the `sausage` front-door CLI
blood run packages/cli -- doctor --json
blood run packages/cli -- guide
blood run packages/cli -- test --json
```
