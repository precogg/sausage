# ADR 0001: Three-Ring Capability Isolation & Standardized `sausage_world`

- **Date:** 2026-12-23
- **Status:** Accepted
- **Amended by:** [ADR 0114](0114-web-stack.md) (adds pure-Blood and browser Ring 1/Ring 2 packages, audited `third_party/` FFI/unsafe, and multiple production entry packages)

## Context
Traditional game engines conflate authoring templates, spatial attachment, runtime memory layout, and execution order into one runtime `Node` / `Actor` tree, while allowing gameplay code unrestricted access to native engine state. Meanwhile, code-first engines that omit a standard handle/pool vocabulary suffer ecosystem fragmentation as every game invents incompatible IDs.

## Decision
1. **Enforce Three-Ring Capability Isolation** via Blood's package manifest and effect system:
   - **Ring 0** (`core`, `world`, consumer `sim/`): `caps: []`, zero `needs`, zero FFI.
   - **Ring 1** (`platform`, `scene`, `render`, `anim`, `ui`, `observe`, `netcode`, `script`, `bridge`, `client`, `cook`, `cli`, consumer `game/`): algebraic `service` contracts only, zero `allow_ffi`.
   - **Ring 2** (`jolt`, `sdl3`, `audio`, `net`, consumer `app/`): the only layer permitted `ffi` / `allow_ffi`.
2. **Ship `packages/world` as Sausage's blessed Ring 0 data vocabulary** (`Handle<T>`, `Pool<T>`, `SparseMap<K, V>`, `TransformGraph`), without forcing an ECS scheduler onto gameplay.
3. **Keep consumer build targets isolated**: `app/` (production ship binary), `dev/` (bridge, labs, tests, game-owned CLI extensions), and optional `editor/` (in-engine visual editor using `sausage_edit`).

## Consequences
- Every Ring 0 and Ring 1 subsystem runs identically in live native builds, headless tests, deterministic replays, and fault-injected mocks.
- Games and third-party Sausage libraries share one handle and spatial-graph vocabulary while retaining explicit control flow.
