# ADR 0002: Steady-Host 4-Tier Hot-Reload & Unifying Checkpoint Spine

- **Date:** 2026-12-23
- **Status:** Accepted
- **Amended by:** [ADR 0101](0101-hot-state-save-and-load.md) (`core.HotState` saves and loads the state, so a state no longer derives `bind.Pack`)

## Context
Live hot-reloading (Handmade Hero's steady platform host + reloadable game unit + live loop-tape) dramatically accelerates human and AI-agent iteration, but retrofitting it onto an engine after subsystems store raw pointers or hidden globals is prohibitively expensive. Blood `0.0.19` ships `@deriver`, `@derive(bind.Pack)`, `@derive(std.Json)`, and `--emit cdylib` with a C-ABI trap firewall.

## Decision
1. **Design all platform boundaries around opaque host IDs** (`MeshId`, `TextureId`, `MaterialId`, `BodyId`, `SoundId`, `PeerId`) owned by the steady host process so live GPU, Jolt, Audio, and ENet resources survive game reloads untouched.
2. **Support a 4-tier automatic reload ladder** in `sausage dev`:
   - Tier 0: Data/Blueprints/Scenes/Assets (incremental cook swap).
   - Tier 1: HLSL Shaders (`SDL_shadercross` live pipeline rebuild; compile error keeps previous shader live).
   - Tier 2: Exact-layout code swap (`@derive(sausage.HotState)` layout fingerprint match → fast ~~`bind.Pack`~~ handoff across `cdylib`, by `HotState.save` and `load` since [ADR 0101](0101-hot-state-save-and-load.md), zero cross-image allocator/static-constant lifetime hazards).
   - Tier 3: Migrating code swap (layout fingerprint mismatch → old image exports `std.Json`, new image Postel-imports with Blood field defaults for added fields + idempotent `on_reload()`).
3. **Unify five features on one Checkpoint (`GameState` + Jolt `SaveState` + optional PsychoScript `PSB1`) + Input Stream spine**: hot-reload rollback, live loop-tape, Game Tape/Film Room, save/load, and optional rollback netcode.
4. **Static linking for ship builds**: `sausage build --release` links host and game statically into a single binary with zero dynamic-library overhead.

## Consequences
- Adding new fields to `GameState` during a live playtest migrates cleanly without closing the window.
- A trapping reload automatically rolls back to the previous working `cdylib` and pre-swap checkpoint.
