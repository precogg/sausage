# ADR 0041: Per-Texture Samplers, Expanded Material Uniforms, and Transparent 3D Surfaces

- **Date:** 2026-12-23
- **Status:** Accepted
- **Refines:** [ADR 0003](0003-two-tier-gpu-and-renderer.md), [ADR 0007](0007-gpu-and-render-as-built.md), [ADR 0022](0022-vfx-particles-trails-decals.md), [ADR 0035](0035-wgsl-shaders.md)

## Context

`packages/render` ([ADR 0007](0007-gpu-and-render-as-built.md) + [ADR 0022](0022-vfx-particles-trails-decals.md) + [ADR 0035](0035-wgsl-shaders.md)) delivers a fast, zero-allocation stylized forward HDR renderer with game-authored WGSL surface shaders (`shaders/surface.part.saus.wgsl`). Auditing real stylized 3D material needs against `packages/render/src/renderer.blood` exposes three immediate constraints:

1. **Single material-wide sampler flag:** In [renderer.blood](../../packages/render/src/renderer.blood), one bit (`platform.MAT_NEAREST`) chooses `nearest` vs `linear` for *all four* texture slots (`tex_0..tex_3`), and all material textures clamp to edge. A stylized character or environment shader frequently needs a **nearest-filtered palette texture** in `tex_0` combined with **linear+mipped decals, emblems, or tiling normal/detail maps** in `tex_1..tex_3`—impossible today.
2. **Tight 4-float material uniform block:** `MaterialDesc` exposes only four floats (`p0..p3`). Stylized multi-layer materials (cel band thresholds, rim width/power, roughness/gloss, normal intensity, wear/stamp strength, secondary tint weights) must either split into redundant shaders or awkwardly bit-pack values into floats.
3. **Opaque-only 3D surfaces:** [ADR 0007](0007-gpu-and-render-as-built.md) only compiles opaque pipelines for `surface.part.saus.wgsl`. Translucent rim-lit ghost actors, volumetric light beams, glass/visors, water planes, and soft translucent 3D world markers currently have no standard 3D mesh path.

## Decision

### 1. Per-Texture Sampler Controls on `MaterialDesc`

Extend `MaterialDesc.flags` ([types.blood](../../packages/platform/src/types.blood)) with per-slot filter and wrap bits while keeping `MAT_NEAREST` backwards-compatible:

```blood
// Filter mode per slot (0 = linear, 1 = nearest)
pub const MAT_TEX0_NEAREST: u32 = 1u32 << 0u32
pub const MAT_TEX1_NEAREST: u32 = 1u32 << 1u32
pub const MAT_TEX2_NEAREST: u32 = 1u32 << 2u32
pub const MAT_TEX3_NEAREST: u32 = 1u32 << 3u32
/// Backwards-compatible shorthand: nearest filtering on all four slots.
pub const MAT_NEAREST: u32 = MAT_TEX0_NEAREST | MAT_TEX1_NEAREST | MAT_TEX2_NEAREST | MAT_TEX3_NEAREST

// Wrap mode per slot (0 = clamp-to-edge, 1 = repeat)
pub const MAT_TEX0_REPEAT: u32 = 1u32 << 4u32
pub const MAT_TEX1_REPEAT: u32 = 1u32 << 5u32
pub const MAT_TEX2_REPEAT: u32 = 1u32 << 6u32
pub const MAT_TEX3_REPEAT: u32 = 1u32 << 7u32

// Pipeline & pass behavior flags (bits 8..15)
pub const MAT_NO_OUTLINE: u32  = 1u32 << 8u32
pub const MAT_NO_SHADOW: u32   = 1u32 << 9u32
pub const MAT_TRANSPARENT: u32 = 1u32 << 10u32
pub const MAT_ADDITIVE: u32    = 1u32 << 11u32
pub const MAT_DOUBLE_SIDED: u32 = 1u32 << 12u32

/// Bit 16 and above are reserved for the game shader's own flags.
pub const MAT_GAME: u32 = 1u32 << 16u32
```

*(Note: verify any existing usages of `MAT_NO_OUTLINE` and `MAT_GAME` across `examples/` and `games/` when updating the bit positions—using named constants keeps all call sites source-compatible.)*

- `packages/render` creates one additional sampler `nearest_repeat` alongside `nearest`, `linear`, and `repeat` (4 total samplers), selecting each slot's sampler independently from `(nearest_bit, repeat_bit)` when building `TextureBind`s.

### 2. Expanded Material Uniform Block (`p0..p11` / 3× `vec4f`)

Expand `MaterialDesc` and `shaders/surface.part.saus.wgsl` from 4 floats to 12 floats (3 `vec4f` vectors, 64 bytes total with `flags` and padding—clean 16-byte WGSL std140 alignment):

```blood
@repr(C) @derive(Copy, std.Json)
pub struct MaterialDesc {
    pub surface: u32 = 0u32
    pub tex_0: u32 = 0u32
    pub tex_1: u32 = 0u32
    pub tex_2: u32 = 0u32
    pub tex_3: u32 = 0u32
    pub flags: u32 = 0u32
    pub p0: f32 = 0.0f32
    pub p1: f32 = 0.0f32
    pub p2: f32 = 0.0f32
    pub p3: f32 = 0.0f32
    pub p4: f32 = 0.0f32
    pub p5: f32 = 0.0f32
    pub p6: f32 = 0.0f32
    pub p7: f32 = 0.0f32
    pub p8: f32 = 0.0f32
    pub p9: f32 = 0.0f32
    pub p10: f32 = 0.0f32
    pub p11: f32 = 0.0f32
}
```

```wgsl
// shaders/surface.part.saus.wgsl
struct Material {
    p: vec4f,      // p0..p3 (backwards-compatible field name!)
    q: vec4f,      // p4..p7
    r: vec4f,      // p8..p11
    flags: u32,
}
```

- Keeping `material.p` as `vec4f` (`p0..p3`) ensures **100% source compatibility** for every existing `.saus.wgsl` surface shader while giving new shaders `material.q` and `material.r`.
- Bump `COOK_VERSION` in `packages/cook/src/kinds.blood` so cached shaders re-cook automatically.

### 3. Transparent and Additive 3D Surfaces (`packages/render`)

Support translucent and additive 3D meshes—both static and skinned—using the exact same `surface.part.saus.wgsl` shader contract:

- **Shader return convention:** Just as in `vfx`, a transparent/additive surface returns linear `vec4f(rgb, alpha)`:
  - For `MAT_TRANSPARENT`: standard alpha blending (`src_alpha` / `one_minus_src_alpha`, or premultiplied inside the pipeline wrapper—using `Premultiplied` blend state with alpha-multiplied RGB or adding `Blend.Alpha` / `Blend.Additive` to `platform.Blend` in `packages/platform/src/gpu.blood` so surface authors simply return `vec4f(linear_rgb, alpha)` cleanly).
  - Adding `Blend.Alpha` and `Blend.Additive` to `platform.Blend` keeps surface shaders simple and consistent with `UiBlend` ([ADR 0036](0036-ui-stage-transforms-canvas-and-fx.md)).
- **Pipeline variants per surface:** Each registered `SurfaceId` builds pipelines for the combinations actually used by live materials (lazily or upfront: opaque back-cull, opaque double-sided, transparent back-cull/double-sided, additive back-cull/double-sided), sharing the same compiled WGSL `ShaderId`.
- **Render order per viewport pane:**
  1. `shadow` pass — opaque meshes without `MAT_NO_SHADOW` (transparent/additive meshes automatically excluded).
  2. `scene` pass — sky, boxes, **opaque** meshes + outlines (transparent/additive meshes automatically excluded from outlines).
  3. `depth` pass (when decals or soft particles are present) — opaque geometry only.
  4. `decals` pass.
  5. **`transparent` / `vfx` pass** — transparent & additive 3D meshes (depth-test ON, depth-write OFF, **sorted back-to-front per viewport** by camera-view distance using zero-alloc scratch buffers) alongside ribbons and billboard particles, followed by debug lines.
- **Hot-reload:** `Render.reload_surface` swaps all active pipeline variants for that `SurfaceId` atomically, keeping the old variants live if compilation fails.

### 4. Multi-Viewport Skinning & Batch Headroom Verification

- Audit and verify `packages/render` dynamic `Stream` buffer growth and `packages/sdl3/csrc/gpu.c` command/bind/pass limits under a realistic high-load stress benchmark:
  - **4 simultaneous split-screen viewports**
  - **22+ skinned characters** (30+ joints each = ~660+ `JointMatrix` entries per frame)
  - **500+ static + transparent meshes**
  - Verified at **`@budget(max_heap_allocs: 0)`** in steady state and documented in `packages/render/src/render_tests.blood`.
- Raise any static C-side ceiling in `packages/sdl3/csrc/gpu.c` if the stress benchmark approaches it, and expose `Stats.transparent_meshes` in `render.Stats`.

## Consequences

- Stylized materials can freely mix crisp nearest-filtered palette swatches with smooth linear+mipped logos, normal maps, and tiling detail textures in one draw call.
- Translucent rim-lit characters, volumetric light beams, glass visors, water, and 3D indicators work natively with custom WGSL shaders and full skeletal skinning.
- Existing shaders and materials remain source-compatible (`material.p` unchanged, `MAT_NEAREST` preserved).

## Checks

- `packages/render` tests (`render_tests`, `extras_tests`):
  - Per-texture sampler test: verify a single material binding nearest-clamp on `tex_0` and linear-repeat on `tex_1` emits distinct `SamplerId`s in `gpu.Probe` and renders cleanly on Vulkan.
  - Expanded uniform test: verify `p0..p11` reach `material.p`, `material.q`, `material.r` in a custom `.saus.wgsl` surface shader.
  - Transparent & additive 3D golden PNG test: render overlapping opaque, transparent (both static and skinned), and additive meshes; verify correct back-to-front sort order, zero shadow cast by transparents, zero outline on transparents, and clean `reload_surface` hot-swap.
  - Multi-viewport stress test: 4 viewports × 22 skinned meshes (30 joints each) + 500 static/transparent meshes, verifying zero skipped draws and `@budget(max_heap_allocs: 0)` steady state.

## Limits

- **Per-object transparency sorting only (not per-triangle or Order-Independent Transparency).** Intersecting or deeply concave single transparent meshes can still self-overlap; games can split intersecting translucent parts or use `MAT_DOUBLE_SIDED` / `MAT_ADDITIVE` where order-independent blending suffices.
- **Refraction / scene-color copy behind transparents is deferred.** Transparent meshes blend over the HDR scene target directly; grabbing a resolved opaque scene copy for screen-space refraction is deferred until needed.
- **Custom vertex shaders and retained 10k-instance batches belong in a separate M3 ADR** (keeping `surface.part.saus.wgsl` fragment-only here).
