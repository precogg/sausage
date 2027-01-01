# ADR 0049: Custom Vertex Shaders for Meshes

- **Date:** 2026-12-24
- **Status:** Accepted
- **Builds on:** [ADR 0003](0003-two-tier-gpu-and-renderer.md), [ADR 0007](0007-gpu-and-render-as-built.md), [ADR 0035](0035-wgsl-shaders.md), [ADR 0041](0041-material-samplers-uniforms-and-transparent-surfaces.md), [ADR 0045](0045-render-look-post-processing-and-quality.md), [ADR 0046](0046-opaque-mesh-batching.md), [ADR 0047](0047-kept-meshes-and-poses-on-the-gpu.md)

## Context

Every 3D mesh drawn by `packages/render`—both per-frame `DrawMesh` batches and GPU-resident `KeptMesh` sets—currently runs a single fixed vertex shader (`shaders/mesh.vert.saus.wgsl`). Games can supply custom fragment shaders (`add_surface`), custom text shaders (`add_text_fx`), and custom 2D UI shaders (`add_ui_fx`), but cannot move or shape mesh vertices on the GPU.

Two real stressors from the first large game expose the cost of that gap:

1. **GPU-kept crowds with per-instance motion:** [ADR 0047](0047-kept-meshes-and-poses-on-the-gpu.md) keeps ~40,000 animated fans on the GPU and draws a stadium in 3–9 ms. During a venue show, each fan hops vertically (`lift`) and flashes (`light`) as a pure function of its static seed, position along the stands, and a handful of per-frame show parameters (`Environment.game_0..3`). Because `KeptMesh` is immutable and there is no custom vertex shader, the game kicks all 40,000 fans out of `kept` back into the CPU `DrawMesh` list—jumping frame time from **3–9 ms to 28–80 ms**.
2. **Dense procedural ground cover (grass blades, ~2.1M triangles in instanced patches):** Each blade clump collapses smoothly to zero area with camera distance, leans by position, and reads painted masks/emblems from material textures (`textureSampleLevel`) in the vertex stage so masked or distant triangles are culled before rasterization. Without custom vertex shaders, the blades cannot be ported at all.

The same primitive also unlocks wind-blown flags and banners, water surface displacement, GPU-driven particle/swarm motion (without misusing bone tables), squash-and-stretch, and vertex animation textures (VAT).

## Decision

Allow any `Surface` in `packages/render` to pair an optional game-authored `.saus.wgsl` vertex shader with its fragment shader, with full access to `frame`, `draw`, skinning, `material` uniforms, and `tex_0..3` samplers, and automatic pipeline parity across scene, depth, shadow, and batch debug passes.

### 1. Low-Level GPU & Cooker Extensions (`platform`, `gpu`, `sdl3`, `cook`)

#### `platform.DrawCall` and `packages/sdl3`
Today `DrawCall` (`packages/platform/src/gpu.blood`) binds textures only to the fragment stage (`first_bind` / `bind_count`) and pushes only two vertex uniform blocks (`vertex_data: [Words; 2]`, occupied by `frame` at slot 0 and `draw` at slot 1).

- Extend `platform.DrawCall` (and `SgDrawCall` in `packages/sdl3/csrc/gpu.h`):
  - `vertex_data: [Words; 3]` — slot 0 = `frame`, slot 1 = `draw`, slot 2 = `material`.
  - `vertex_first_bind: u32 = 0u32`, `vertex_bind_count: u32 = 0u32` — run of `TextureBind` entries bound to the vertex stage.
- In `packages/sdl3/csrc/gpu.c`:
  - Call `SDL_BindGPUVertexSamplers` when `p->vertex.samplers > 0`.
  - Update `draw_fault` (and `gpu.Graph` validation in `packages/gpu`) to verify `d->vertex_bind_count == p->vertex.samplers` and valid texture/sampler IDs, and bump `g->pushed[0]` tracking from 2 to 3 uniform slots.

#### `packages/cook/src/shader.blood` — SDL_GPU Vertex Binding Order
Per `SDL_CreateGPUShader` (`SDL_gpu.h`), Vulkan SPIR-V vertex shaders share descriptor set `0` in strict order: **sampled textures first (`0 .. num_samplers - 1`), then storage textures, then read-only storage buffers (`num_samplers + slot`)**; vertex uniform buffers live in set `1`.

- Allow `.Texture` and `.Sampler` globals in vertex shaders in `cook_shader` (set `0`).
- Collect resource counts before emitting `bnaga.spv.Remapping` so vertex `.Storage` bindings are shifted by `+ samplers` automatically:
  - Authors continue writing `@slot(0)` for `joint_rows` (storage) and `@slot(0..3)` for `tex_0..3` / `smp_0..3` (textures/samplers) without manual offset math.
- Add `ShaderUse.SurfaceVert` (detected by `#include "surface_vert"`), rejecting files that include conflicting contract parts (`shader.two_kinds`) and protecting engine-owned uniform slots `0`, `1`, and `2` (`frame`, `draw`, `material`) with actionable diagnostics.
- Bump `COOK_VERSION` so cooked engine and game shaders stay in lockstep.

### 2. The Vertex & Fragment Shader Contract (`shaders/`)

#### Canonical Varyings (`shaders/mesh_io.part.saus.wgsl`)
Extend `Surface` with two generic user-defined varyings from the vertex stage:

```wgsl
struct Surface {
    @location(0) world: vec3f,
    @location(1) normal: vec3f,
    @location(2) uv: vec2f,
    @location(3) uv2: vec2f,
    @location(4) @interpolate(flat) inst: vec4u,
    @location(5) @interpolate(flat) param: vec4f,
    @location(6) extra_0: vec4f,                   // smoothly interpolated user data
    @location(7) @interpolate(flat) extra_1: vec4f, // flat user data (e.g. per-clump mask/color)
    // Since ADR 0055 also @location(8) color: vec4f, that of the vertices.
    @builtin(front_facing) front: bool,
}
```

- Built-in `shaders/mesh.vert.saus.wgsl` outputs `vec4f(0.0)` for `extra_0` and `extra_1`.
- Existing fragment shaders that only read `world..param` require **zero source changes**.

#### Game Vertex Shader Part (`shaders/surface_vert.part.saus.wgsl`)
A game vertex shader includes `"surface_vert"` and writes `@vertex fn main(v: Vertex, i: Instance) -> VertOut`:

```wgsl
#include "surface_vert"

@vertex fn main(v: Vertex, i: Instance) -> VertOut {
    var out = mesh_vertex(v, i);
    out.world.y += sin(frame.time.x + i.param.x) * frame.game[0].x;
    return project_vertex(out);
}
```

`surface_vert.part.saus.wgsl` declares:
- Everything from `mesh.part.saus.wgsl`: `frame` (`@slot(0)` uniform), `draw` (`@slot(1)` uniform), `joint_rows` (`@slot(0)` storage), `Vertex`, `Instance`, `skin(v, i)`, `place(i, p)`, `rotate(q, p)`.
- `@slot(2) var<uniform> material: Material` — exact same layout (`p`, `q`, `r`, `flags`, `pad_bounds`) as `surface.part.saus.wgsl`.
- `@slot(0..3) var tex_0..3: texture_2d<f32>` and `@slot(0..3) var smp_0..3: sampler` — bound to the material's `tex_0..3` and per-slot samplers (sampled in WGSL with explicit LOD via `textureSampleLevel(tex_0, smp_0, uv, 0.0)`).
- `VertOut` (matching `Surface` locations `0..7` + `@builtin(position) clip`) and `vertex_out(...)` helper that projects `frame.view_proj * vec4f(world, 1.0)`.
- `mesh_vertex` supplies the skinned world position, normal, UVs, instance additions and zero extras. `project_vertex` finishes projection and applies hull extrusion during ink. Authors who bend geometry supply its corrected normal. Raw WGSL entry points may take `@builtin(vertex_index)` and `@builtin(instance_index)`. These are draw indices and may change with batching. Use instance attributes for persistent identity.
- Preserve the entire pane frame for each cascade, replacing only `view_proj`. Eye, camera axes, viewport, time and game values always describe the original pane. Read `draw.pass_id` using `PASS_SCENE`, `PASS_DEPTH`, `PASS_SHADOW`, `PASS_BATCH` or `PASS_INK`. Compute deformation from the same inputs across passes.
- Validate against the maximum interface, then create vertex shaders with **actual reflected counts**. The highest used sampler slot plus one determines the storage offset, even for sparse slots. A shader reading no material or textures requires neither binding.
- Parity covers geometry. A fragment discard cannot affect the empty depth fragment. Reserve shared UV, base texture and material cutoff semantics for a separate alpha-test feature across scene, depth, shadow and ink. Previous-frame motion and compute culling remain separate work.

### 3. Renderer API & Pipeline Lifecycle (`platform.Render`, `packages/render`)

Add orthogonal surface-pair methods on `platform.Render` without breaking existing fragment-only `add_surface`:

```blood
// Existing (unchanged: uses built-in MESH_VERT)
fn add_surface(cooked: [u8]) -> SurfaceId
fn reload_surface(surface: SurfaceId, cooked: [u8]) -> bool

// New: pair a custom vertex shader with a fragment shader (empty `vert` uses MESH_VERT; empty `frag` uses built-in LIT_FRAG)
fn add_surface_pair(vert: [u8], frag: [u8]) -> SurfaceId
fn reload_surface_vertex(surface: SurfaceId, vert: [u8]) -> bool
```

For example, load a cooked vertex asset with the built-in lit fragment. A half-metre bound covers a sine wave with amplitude at most 0.5 m. The [wave example](../../examples/render_proof/shaders/wave.saus.wgsl) uses this limit.

```blood
let vert = platform.Assets.read("wave.saus.wgsl")
let surface = platform.Render.add_surface_pair(vert.view_of(), [])
let paint = platform.Render.add_material(platform.MaterialDesc { surface: surface.raw, pad_bounds: 0.5f32 })
```

Check both handles before drawing. Use `platform.Assets.read` for each stage of a pair. The existing `AssetStore.surface` path loads a single fragment shader.

- **Surface interface validation (`packages/render/src/surfaces.blood`):**
  - Define `SURFACE_VERT: ShaderDesc = { stage: .Vertex, samplers: 4, storage_buffers: 1, uniform_buffers: 3 }`.
  - `check_surface_vertex(cooked)` verifies the cooked shader stays within `SURFACE_VERT` (a shader may use fewer resources; exceeding it fails with a structured `core.Diagnostic`).
- **Pipeline ownership & laziness:**
  - `Surface` stores `vertex: ShaderId` (when zero, uses built-in `MESH_VERT` and shares the global `mesh_depth` / `mesh_shadow` / `batch` pipelines—zero extra pipelines for standard surfaces).
  - When `vertex` is valid, `Surface` lazily builds and owns its custom `depth[2]`, `shadow[2]` (only if a material without `MAT_NO_SHADOW` uses it), and `batch[2]` pipelines (combining the vertex shader with `DEPTH_FRAG` and `BATCH_FRAG`), rebuilding them on `set_quality` (sample count changes) and `reload_surface_vertex`, and releasing them cleanly on `release_surface`.
  - **Outlines:** Share extrusion math with the built-in ink shader and use a fragment adapter for the mesh varyings. Raw shaders bypassing projection must implement extrusion or opt out with `MAT_NO_OUTLINE`.
- **Hot-reload (`sausage dev`):**
  - `reload_surface_vertex` and `reload_surface` target ~50 ms to swap either half independently (Tier 1). On compile or pipeline creation error, the previous working pipelines stay live and the compiler reports WGSL source locations when available. Driver rejections carry the backend diagnostic.
  - Wire `add_surface_pair` and `reload_surface_vertex` through `packages/guest` and `packages/runner`, bumping `SAUSAGE_API_VERSION`.

### 4. Conservative Culling Bounds (`pad_bounds`)

Frustum culling ([ADR 0047](0047-kept-meshes-and-poses-on-the-gpu.md)) and shadow cascade culling ([ADR 0045](0045-render-look-post-processing-and-quality.md)) compute bounding spheres on the CPU from rest/posed vertices. If a custom vertex shader displaces vertices outward (e.g. a 0.35 m hop or 0.15 m blade height), the GPU would otherwise pop parts at frustum or shadow edges.

- Add `pub pad_bounds: f32 = 0.0f32` to `platform.MaterialDesc` (meters added to the world-space bounding sphere radius of any `KeptPart` or dynamic shadow caster using that material).
- Reject negative and non-finite values with `material.out_of_range` and nonzero padding on surface zero with `material.unused_slot`.
- Keep the original sphere on each part. Apply the active material’s padding before frustum and cascade tests so a `DrawKept` material override uses its own limit. Expand dynamic caster bounds after posing and scaling. Distance bands still measure distance to the center.
- Use `clamp_displacement(delta)` to opt into limiting world-space motion. Use `Session.kept()` and `KeptPartView.bounds_lines` to compare the original and padded spheres of a part's default material. The `lift` and `heat` example pair shows the unclamped magnitude, with red beyond the bound.

### 5. Observability & Zero-Allocation Steady State

- `DebugView.Batches` renders custom-vertex meshes through the corresponding batch pipeline, showing displaced silhouettes in their batch colors.
- `render.Stats` / `Session.describe()` record vertex-bound sampler counts and custom-vertex draws; `Session.kept()` reports the padded bounding sphere radius (`reach`) so agents can verify culling margins directly in JSON.
- All vertex uniform/bind packing reuses `r.graph.data` and `r.graph.binds`—zero heap allocations per steady frame (`@budget(max_heap_allocs: 0)`).

## Alternatives Considered

- **Per-instance dynamic side-channel buffer on `KeptMesh`:** Lets the CPU stream updated `vec4f` values for kept instances each frame. Rejected as the primary solution because it still requires an O(N) CPU loop + PCIe upload every frame for 40,000 fans, and cannot solve procedural vegetation/grass blades or vertex texture reads. Remains completely orthogonal and can still be added later if a game has non-procedural per-instance CPU state. [ADR 0060](0060-kept-meshes-values-of-a-frame-and-stretch.md) added it: a game's show was not a formula that fit in `frame.game`.
- **Independent `VertShaderId` on `MaterialDesc`:** Decouples vertex and fragment shaders into separate handles. Rejected because `extra_0` / `extra_1` couple a vertex shader tightly to its fragment shader, and independent pairing creates an M×N pipeline cache matrix without meaningful reuse. `add_surface_pair` keeps `Surface` as one atomic, hot-reloadable unit.
- **Text-splicing a user hook inside `mesh.vert.saus.wgsl`:** Would avoid declaring `VertOut`, but breaks WGSL line/column error spans and deviates from [ADR 0035](0035-wgsl-shaders.md)’s clean `#include` part model.

## Verification Plan

1. Test skinning with zero samplers, only slot 0 and only slot 3. Verify the device receives the reflected counts. **Cooker tests (`packages/cook`):** Vertex shader with `tex_0..3` + `joint_rows` produces SPIR-V with samplers at set 0 bindings `0..N-1` and storage buffer at binding `N`; conflicting `#include "surface"` + `#include "surface_vert"` fails with `shader.two_kinds`; raw `@group`/`@binding` and uniform slot collisions fail with exact line/column diagnostics.
2. **GPU parity tests (`packages/render`):**
   - Displaced `KeptMesh` (vertex shader lifting by `param` + `frame.game[0]`) matches CPU-displaced `DrawMesh` to the pixel across scene, depth/fog, occlusion, shadow cascades, and `DebugView.Batches`.
   - Vertex-stage texture sampling (`textureSampleLevel` masking/scaling triangles to zero area) matches expected pixels and passes `extra_0` / `extra_1` cleanly to the fragment shader.
   - `pad_bounds` keeps an otherwise off-frustum displaced `KeptPart` visible when displaced into view.
   - `reload_surface_vertex` swaps live on valid WGSL and preserves the prior pipeline on invalid WGSL.
   - Steady-frame `@budget(max_heap_allocs: 0)` test wrapper passes with custom-vertex `DrawMesh` and `KeptMesh` draws.
3. **Perf benchmark (`examples/render_proof`):** 40,000 kept skinned meshes with custom vertex wave displacement runs at the same CPU time as static kept meshes (<0.5 ms CPU).

4. Run `blood run --release examples/render_proof -- --vertex-bench` for median CPU submission and elapsed time through GPU completion. Compare static, arithmetic and texture-driven patches, near and far, with shadows off and with multiple cascades. Degenerate triangles still cost vertex work. Check animated ink and two panes with distinct camera positions and multiple cascades.

## Limits

- **Vertex texture reads must use explicit LOD (`textureSampleLevel`).** WGSL forbids implicit-derivative `textureSample` in vertex stages.
- **`pad_bounds` is author-supplied.** Understating maximum vertex displacement can cause popping at frustum or shadow-cascade borders; `Session.kept()` exposes `reach` for inspection.
- **Compute-driven indirect culling remains out of scope.** Per-patch `KeptPart` CPU frustum/distance culling handles instanced foliage and crowds without requiring compute pipelines.
