# ADR 0003: Two-Tier Rendering (`sausage_gpu` + `sausage_render`) & Zero Game-Specific Fields

- **Date:** 2026-12-23
- **Status:** Accepted

## Context
An early renderer prototype proved `SDL_GPU` (Vulkan HDR + 4x MSAA + shadow map + 2D UI + offscreen readback) works cleanly from Blood, but embedded driver-game-specific fields (`number`, `name_0..3`, helmet finishes) directly in `platform.DrawMesh` and `platform.Material`.

## Decision
1. **Split rendering into two tiers**:
   - **Tier 1 (`sausage_gpu`)**: Low-level explicit render-graph and resource API over `SDL_GPU` with `SDL_shadercross` reflection (SPIR-V, DXIL, MSL), multi-viewport/scissor, and native offscreen readback.
   - **Tier 2 (`sausage_render`)**: Opinionated stylized Forward+ pipeline built *on top of* `sausage_gpu` (shadow pass → HDR MSAA scene → tonemap/post-FX → 2D UI → optional semantic debug overlay).
2. **Eliminate all game-specific fields from engine draw structs.** `DrawMesh` carries generic `mesh`, `material`, transform, `first_joint`, and generic per-instance shader payload words (`u32` / `f32` slots). Games define their own material/instance uniform structs (optionally emitting HLSL headers via Blood's `abi` package) and plug in custom HLSL shaders.

## Consequences
- The driver game stays simple on top of `sausage_render` while plugging in its cel/palette/ink/jersey-SDF shaders from `game/`.
- Future games with radically different rendering needs can drop down to `sausage_gpu` without fighting the engine.
