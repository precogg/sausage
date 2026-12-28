# ADR 0113: Bounded Smooth Voxel Volumes, Surface Nets Extraction, and Volumetric Spatial Queries (`packages/voxel`)

- **Date:** 2026-12-28
- **Status:** Proposed
- **Builds on:** [ADR 0001](0001-three-ring-workspace-and-dependencies.md), [ADR 0032](0032-core-math-geometry-and-rng.md), [ADR 0038](0038-procedural-geometry-and-parametric-layout.md), [ADR 0040](0040-physics-shapes-kinematic-motion-and-colliders.md), [ADR 0047](0047-kept-meshes-and-poses-on-the-gpu.md), [ADR 0054](0054-compatibility-matrix.md), [ADR 0074](0074-core-and-optional-modules.md), [ADR 0092](0092-how-we-write-adrs.md), [ADR 0096](0096-navmesh-from-3d-scenes.md), [ADR 0100](0100-jobs-and-effort-budgeting.md)

## Open questions

1. **Brick-sparse (`8³` bricks with uniform collapse) vs. flat dense `Vec<f32>` for `Volume` storage?** A flat dense array is ~150 lines simpler, but a `256 × 128 × 256` volume (`64 m × 32 m × 64 m` at `0.25 m`) takes 32 MiB in RAM and forces extraction and raycasting to touch 80–90% solid/open cells. Brick-sparse (`8³`) adds ~200 lines for the brick table and 1-voxel halo copy, cuts memory and extraction work 5–8× on typical caves/arches, and maps cleanly to chunked extraction and compact serialization. *(Recommended: brick-sparse `8³` with automatic uniform collapse and optional conservative coarse-bound skipping during evaluation.)*
2. **Should `packages/voxel` depend on `packages/geo` (Ring 0, Optional) or only `packages/core`?** Depending on `packages/geo` reuses `geo.MeshBuilder`, `to_gsm2()`, `MeshStats`, and `geo.LineSegment` without duplicating `GSM2`/`GSM3` encoding, while staying strictly Ring 0 (`caps: []`, zero FFI). Depending only on `packages/core` keeps `voxel` standalone for physics-only tools at the cost of a second `GSM2` writer or a glue package. *(Recommended: depend on `packages/core` and `packages/geo`.)*
3. **Should the compact binary codec (`SGVOX01`, loaded via existing `.data.*` / `assets.Kind.Data`) land in Slice 4, or wait until a game proves offline-baked volumes are needed over runtime seed generation?** Seeded caves generated in `< 200 ms` at level load can feed `GSM2` + `Physics.add_triangle_mesh` directly, whereas larger baked volumes or `.patty`-packed query grids benefit from persisted `SGVOX01`. *(Recommended: settle the `SGVOX01` format in this ADR and build it in Slice 4 once Slices 1–3 prove generation and query timings on real chambers and arches.)*
4. **Provide both field-backed queries (`Volume.raycast`, `Volume.sample`) AND exact triangle-backed queries (`SurfaceIndex` built during Surface Nets extraction)?** Field-only queries need no mesh memory, but on distorted SDFs the trilinear isosurface can differ from the Surface Nets mesh by up to ~0.2 voxels; `SurfaceIndex` maps each active cell to its emitted triangles so clearance checks, connectivity refinement, and surface probes agree to the millimetre with the visible mesh and Jolt collider (~2–6 MiB for a 100K-triangle cave). *(Recommended: provide both, with `SurfaceIndex` optional and built on demand from extraction.)*
5. **Include brick-stepped multi-tick cursors (`step(max_bricks: u32)`) in Slice 4 without depending on `packages/jobs`?** Following [ADR 0100](0100-jobs-and-effort-budgeting.md)'s `nav.PathCursor` / `SceneSpawnStepper` pattern, plain-`u32` steppers let games generate or extract a seeded volume across loading frames without hitching, while simple callers use one-shot `Volume.build` / `extract_mesh`. *(Recommended: yes, in Slice 4.)*

## Context

### Problem & driving use cases

Sausage currently builds procedural 3D geometry via `packages/geo` ([ADR 0038](0038-procedural-geometry-and-parametric-layout.md))—extruded profiles, lathes, sweeps, and 2D/2.5D parametric layouts—and static collision via `TriangleMesh` and `Heightfield` in `packages/jolt` ([ADR 0040](0040-physics-shapes-kinematic-motion-and-colliders.md)). Neither heightfields nor `geo`'s explicit 2D-profile sweeps handle organic 3D volumetric spaces with true overhangs, stacked passages (a route passing directly beneath another passage), stone arches, or smooth volumetric blending:

- **Subterranean caves & flooded passages:** A seeded cave needs a guaranteed navigable route shaped with swept cuts, smooth unions, and deterministic 3D distortion; unified render and collision geometry extracted from one surface; player-volume (capsule) connectivity validation so detail never pinches a passage shut; and surface ray/clearance queries that work when a floor and an overhead shelf coexist at the same `(x, z)`.
- **Underwater arches & shelves:** A stone arch over a seabed needs the same 3D volumetric queries: verifying that a submarine or swimming creature clears the opening, anchoring props/vegetation to surface normals, and testing line-of-sight occlusion through solid rock.

Both use cases need **bounded smooth scalar fields** (not infinite streaming worlds or runtime mining) and **strict game-agnostic separation**: the engine owns volume storage, deterministic SDF/noise primitives, isosurface extraction, and spatial/clearance queries, while each game owns passage layouts, geology, shading, and visual recipes.

### Code-verified ground truth in Sausage today

Inspecting the current repository establishes seven hard constraints that shape this design:

1. **Ring 0 boundaries ([rules.blood](../../packages/cli/src/rules.blood), [rules_tests.blood](../../packages/cli/src/rules_tests.blood)):** `cli.RING_0` currently lists 7 packages (`core`, `world`, `time`, `geo`, `nav`, `nav_bake`, `jobs`, [rules.blood:7](../../packages/cli/src/rules.blood#L7)). `sausage check` and `rules_tests.blood:133-143` enforce `caps: []`, `!ffi`, zero `std.perf`/`std.sync`/`effort` in non-test sources, and Ring 0 packages depending only on other Ring 0 packages.
2. **Mesh format (`GSM2`/`GSM3`/`GSM4`, [gsm2.blood](../../packages/geo/src/gsm2.blood), [mesh.blood](../../packages/render/src/mesh.blood)):** Rendered meshes use **32-bit unsigned indices (`u32`)** (no 65,535-vertex split cap), 52-byte (`GSM2`) or 60-byte (`GSM3`/`GSM4`, adding 4×`u16` linear RGBA vertex color) vertices. `geo.MeshBuilder` ([packages/geo/src/mesh.blood](../../packages/geo/src/mesh.blood)) validates finiteness, non-zero normals, and degenerate triangles (`is_thin`, height `< 1e-7 * longest`, [mesh.blood:130-137](../../packages/geo/src/mesh.blood#L130-L137)). `assets.Kind.Mesh` already cooks `.mesh` files directly via `render.check_mesh` ([kinds.blood:69-72](../../packages/cook/src/kinds.blood#L69-L72)), and `assets.Kind.Data` already passes game-owned `.data.*` files through unchanged ([assets/kinds.blood:60-66](../../packages/assets/src/kinds.blood#L60-L66)).
3. **Frustum & shadow culling via `KeptPart` ([kept.blood](../../packages/platform/src/kept.blood), [render/kept.blood](../../packages/render/src/kept.blood)):** Static meshes placed in `platform.KeptSet` are frustum-culled and shadow-cascade-culled **per `KeptPart`** (each part carries its own bounding sphere and `[near, far)` distance range; one buffer holds up to `MOST_BYTES = 2 GiB`). Splitting a large voxel volume into spatial render chunks maps directly onto `KeptPart` with zero renderer changes.
4. **Jolt `TriangleMesh` collider cap & internal edge removal ([jolt_shim.cpp](../../packages/jolt/csrc/jolt_shim.cpp), [colliders.h](../../packages/jolt/csrc/colliders.h), [ADR 0040](0040-physics-shapes-kinematic-motion-and-colliders.md)):**
   - **`kMaxColliders = 256`** ([jolt_shim.cpp:55](../../packages/jolt/csrc/jolt_shim.cpp#L55)) and `kMaxBodies = 2048` ([jolt_shim.cpp:53](../../packages/jolt/csrc/jolt_shim.cpp#L53)). Registering one Jolt collider per `16³` render chunk of a `256 × 128 × 256` volume (`400+` non-empty chunks) would exhaust `kMaxColliders` and fail with `physics.colliders_full`.
   - Conversely, Jolt's `MeshShape` builds its own internal BVH: ADR 0040 benchmarked a single 100,352-triangle `TriangleMesh` at 55 ms build time and 0.02 ms / 24 KiB light snapshot save ([ADR 0040](0040-physics-shapes-kinematic-motion-and-colliders.md)).
   - `jolt_shim.cpp:732` sets `mEnhancedInternalEdgeRemoval = true` on all `TriangleMesh` bodies, and `colliders.h:90-99` requires **CCW front-face winding** (front side blocks bodies and hits `platform.Cast` rays/capsules; back side passes through). Unwelded chunk boundaries appear to Jolt as active open edges and cause ghost-collision snags.
   - `Physics.add_triangle_mesh` takes `([core.V3], [u32])` and deduplicates by 128-bit content hash, making reload idempotent.
5. **Surface shading & triplanar readiness ([pbr.part.saus.wgsl](../../shaders/pbr.part.saus.wgsl), [mesh_io.part.saus.wgsl](../../shaders/mesh_io.part.saus.wgsl)):** Every surface shader receives centroid-interpolated `s.world`, interpolated `s.normal`, `s.uv`, `s.uv2`, and linear `s.color`. Built-in `Standard` derives tangent space from `dpdx(s.world)` / `dpdx(s.uv)` and falls back cleanly to the geometric normal when UVs collapse (`det == 0`, [pbr.part.saus.wgsl:12-23](../../shaders/pbr.part.saus.wgsl#L12-L23)); games using custom `.saus.wgsl` triplanar shaders project directly from `s.world` and `s.normal`.
6. **Navigation bridge (`packages/nav_bake`):** `nav_bake.Solid { form: .Mesh, points, corners }` ([ADR 0096](0096-navmesh-from-3d-scenes.md)) accepts plain `Vec<core.V3>` + `Vec<u32>`, so a voxel surface can feed `nav_bake` directly without coupling `voxel` to `nav_bake`.
7. **Core math & Blood constraints ([math.blood](../../packages/core/src/math.blood), [geometry.blood](../../packages/core/src/geometry.blood), [level.blood](../../packages/nav/src/level.blood), [ADR 0100](0100-jobs-and-effort-budgeting.md)):** `packages/core` has `V3`, `Aabb`, `Ray`, `Plane`, `Sphere`, `Rng`, `Limit`, and `Diagnostic`, but no 3D integer coordinates, hash noise, or SDF primitives. `@derive(core.HotState, std.Json)` forbids fixed-size arrays (`[T; N]`). Blood closures are second-class (inline literals only; cannot be stored in structs). Ring 0 binary codecs (`SGNAVL01`) use 8-byte ASCII magic + `std.hash.crc32`.

### What other engines do, what breaks, and what Sausage adopts or rejects

| Engine / Library | Approach | What developers actually use, avoid, and complain about | Sausage's stance |
| --- | --- | --- | --- |
| **Naive Surface Nets** ([Gibson 1998](https://www.merl.com/publications/TR98-24), [0fps.net](https://0fps.net/2012/07/12/smooth-voxel-terrain-part-2/), [fast-surface-nets-rs](https://github.com/bonsairobo/fast-surface-nets-rs)) | Dual method: 1 vertex per active cell at average edge zero-crossing; quads across sign-change grid edges; padded chunk boundary + central-difference gradient normals | **Used for** smooth organic caves and terrain: ~30–50% fewer triangles than Marching Cubes, no 256-case lookup tables, clean chunk stitching via 1-voxel halo + omitting positive-boundary quads. **Complaints:** rounds off sharp corners; naive post-smoothing shrinks passages and opens chunk seams; diagonal saddle cells produce pinched non-manifold vertices (fixed in VTK via cell vertex-splitting, [vtkSurfaceNets3D](https://vtk.org/doc/nightly/html/classvtkSurfaceNets3D.html)); multi-resolution LOD stitching is painful. | **Adopt** padded Surface Nets with field-gradient normals and canonical owner-cell quad bijection. **Reject** naive Laplacian smoothing (volume loss) and v1 LOD stitching; report pinch/non-manifold counts in `ExtractStats`. |
| **Marching Cubes & Transvoxel** ([Transvoxel](https://transvoxel.org/), [godot_voxel](https://github.com/Zylann/godot_voxel)) | Primal edge vertices via lookup tables + transition cells for LOD seams; 8/16-bit SDF channels | **Used for** infinite LOD smooth terrain in Godot (`VoxelLodTerrain`). **Complaints:** 8-bit SDFs cause terracing/normal banding; reverse-SDF sign bugs and non-unit gradients break edits/queries; Transvoxel tables are opaque and micro-seams/normal discontinuities appear across async LOD transitions; custom C++ engine modules hurt build/CI friction; synchronous concave physics bakes stall gameplay. | **Adopt** `f32` in-memory + `i16` narrow-band persistence (never `i8`), explicit sign convention (`< 0` solid), and pure-Blood zero-FFI packaging. **Reject** Transvoxel and LOD tables until Workstream J proves a real bottleneck. |
| **Dual Contouring** ([Ju et al. 2002](https://www.cs.rice.edu/~jwarren/papers/dualcontour.pdf)) | Dual method placing 1 vertex per cell by minimizing a Quadratic Error Function (QEF) over Hermite edge intersections + normals | **Used for** sharp architectural cliffs/CSG mixed with smooth terrain. **Complaints:** high implementation complexity, numerical QEF instability (vertices escaping cells), heavy Hermite storage overhead per edge, and complex manifold stitching. | **Reject for v1.** Organic rock/reef geometry needs smooth surfaces, not sharp Hermite creases; architecture stays cleanly extensible if a future game needs a QEF extractor. |
| **Unreal Voxel Plugin** ([voxelplugin.com](https://voxelplugin.com/)) | Chunked smooth SDF + node graph + async collision cooking + multi-material splatting | **Used for** destructible caves and large terrains. **Complaints:** runtime digging causes CPU/collision bake hitches; multi-material per-chunk sections cause draw-call explosions; triplanar shader cost; netcode replication of arbitrary deformations is hard. | **Adopt** single-material world-space triplanar + unified render/collision extraction. **Reject** runtime excavation, visual node graphs, and multi-material chunk splitting in v1. |
| **OpenVDB / NanoVDB** ([openvdb.org](https://www.openvdb.org/)) | Hierarchical sparse B+ trees (`8³`–`32³` leaf bricks) for narrow-band level sets | **Used for** sparse memory layout where 80–90% of a volume is uniform solid or open air. **Complaints:** C++ dependency, heavy offline VFX focus; NanoVDB locks topology as read-only for GPU rendering. | **Adopt** the sparse `8³` narrow-band brick insight in pure Blood (flat 1-level brick table, no multi-level pointer tree). **Reject** C++ VDB dependencies. |
| **Inigo Quilez SDFs & Distance Transforms** ([distfunctions](https://iquilezles.org/articles/distfunctions/), [smin](https://iquilezles.org/articles/smin/), [Felzenszwalb & Huttenlocher 2012](https://theoryofcomputing.org/articles/v008a019/)) | Exact analytical SDF primitives + polynomial smooth blends (`smin`); separable `O(N)` Euclidean Distance Transform (EDT) | **Used universally** for procedural caves, arches, and clearance checks. **Pitfall:** adding noise/warps breaks the `|∇d| = 1` Eikonal property, causing naive sphere-tracing to overshoot thin walls and raw `d(p) >= r` to misreport clearance. | **Adopt** exact primitives + polynomial `smin` (zero trig/exp, bounded support) + DDA raycasting (immune to `|∇d| > 1`) + conservative EDT refined by local triangle checks for clearance. |

**Where evidence is thin:** Blood 0.0.25 release-build throughput of pure-Blood 3D hash FBM evaluation, Surface Nets extraction, and separable 3D EDT on a `256 × 128 × 256` volume has not been benchmarked yet (performance targets in Rollout must be measured on a real prototype in Slice 1/2). Cross-platform bit-identity of `f32` noise/extraction across Linux x86-64, Windows x86-64, and macOS arm64 (specifically FMA contraction) is untested until wired into `compat/checks.toml`.

## Decision

### 1. Package Boundary, Rings, Module Tier & Reload Tier

| Property | Choice |
| --- | --- |
| **Package** | `packages/voxel` (new) |
| **Ring** | **Ring 0** (`caps: []`, zero `needs`, zero FFI, zero `std.perf`, zero `std.sync`, zero `effort`). Depends only on `packages/core` and `packages/geo`. Added to `cli.RING_0` ([rules.blood:7](../../packages/cli/src/rules.blood#L7)) and `AGENTS.md` Hard Invariant #2. |
| **Module tier ([ADR 0074](0074-core-and-optional-modules.md))** | **Optional** (3D & Presentation / Geometry). Games that do not list `voxel` in `package.blood` pay zero compile time, binary size, or sync cost. |
| **Reload tier ([ARCHITECTURE.md](../ARCHITECTURE.md))** | **Tier 0** for baked `.mesh` and `.data.vox` assets; **Tier 2 / Tier 3** for small config/spec structs (`GridSpec`, `ExtractOptions`, `ClearanceSpec` derive `core.HotState` and `std.Json`). Large `Volume` and `SurfaceIndex` buffers are **not** `HotState` fields—games keep compact `(seed, version, spec)` in `GameState` and hold the built `Volume` / `SurfaceIndex` outside `GameState` (rebuilt or reloaded in `on_reload()`). |
| **Hard Invariants** | Zero game-specific concepts (Invariant 1); strict Ring 0 isolation (Invariant 2); structured `core.Diagnostic` with `code`, `path`, `expected`, `actual`, `fix` and zero `NaN` propagation (Invariant 3); `@budget(max_heap_allocs: 0)` on all runtime query paths (Invariant 4); typed Blood structs + JSON/TOML parity on configs/recipes (Invariant 5); JSON/text stats, `geo.LineSegment` debug hooks, and 2D slice probes (Invariant 6); zero dev/cooker coupling in `packages/voxel` (Invariant 7). |

### 2. Coordinate System, Sign Convention & Brick-Sparse `Volume`

- **Coordinates:** Metres, `+Y` up, right-handed, matching `packages/core` and `packages/geo`. Sample `(x, y, z)` (`0 <= x < nx`, `0 <= y < ny`, `0 <= z < nz`) lies at `world(x, y, z) = origin + V3(x, y, z) * voxel_size`.
- **Canonical sign convention (enforced everywhere):**
  - **`d < 0.0f32`** = **solid** (matter).
  - **`d >= 0.0f32`** = **open** (air / fluid; `d == 0.0` belongs to open space as a single consistent tie-break across extraction, raycasting, clearance, and connectivity).
  - Outward gradient `∇d` points **from solid into open space**, matching outward rendered normals and Jolt CCW front faces.
- **Brick-sparse `8³` storage (`Volume`):**
  - `BRICK_SIZE = 8u32` (`512` `f32` samples = 2 KiB per active brick).
  - Logical brick grid dimensions `bx = (nx + 7) / 8`, `by = (ny + 7) / 8`, `bz = (nz + 7) / 8`.
  - Flat brick index table `brick_table: Vec<u32>` of length `bx * by * bz`:
    - `BRICK_UNIFORM_OPEN` (`0`): all valid samples in the brick equal `+band_m` (open).
    - `BRICK_UNIFORM_SOLID` (`1`): all valid samples in the brick equal `-band_m` (solid).
    - `2 + k`: active dense brick `k` stored contiguously in `bricks: Vec<f32>` at offset `k * 512`.
  - Partial boundary bricks (when `nx`/`ny`/`nz` is not a multiple of 8) check uniform collapse **only over in-bounds samples** (`x < nx && y < ny && z < nz`) and pad out-of-bounds lanes with the clamped nearest valid sample so internal loops stay branch-free.
  - **Automatic collapse & exactness:** During evaluation, any brick whose in-bounds samples are all `>= +band_m` collapses to `BRICK_UNIFORM_OPEN`, and all `<= -band_m` collapses to `BRICK_UNIFORM_SOLID` (default `band_m = max(4.0 * voxel_size, 0.5)`). Arbitrary user closures evaluate every in-bounds sample unless the caller explicitly provides a **conservative coarse bound** (`BrickHint { Solid, Open, Mixed }` over the brick's world `Aabb`), ensuring zero silent feature drops.
- **Hard safety limits (`VolumeLimits`, preventing OOM / runaway loops):**
  - `voxel_size`: finite, in `[0.01, 100.0]` m (`voxel.bad_voxel_size`).
  - `origin`: finite, each coordinate in `[-16_384.0, +16_384.0]` m (`voxel.bad_origin`), keeping `f32` precision sub-millimetre (matching [ADR 0096](0096-navmesh-from-3d-scenes.md)).
  - `dims`: each axis in `[2, 1024]`, total logical samples `nx * ny * nz <= 67_108_864` (64M), active bricks `<= max_active_bricks` (default `32_768` = 64 MiB `f32`) (`voxel.limit`).
  - Any `NaN` or `±Inf` produced during sampling or stamping fails immediately with `voxel.not_finite` naming the exact `(x, y, z)` sample and world position.

```blood
namespace voxel

@derive(Copy, Eq, Hash, std.Json, core.HotState)
pub struct IV3 { pub x: i32 = 0i32, pub y: i32 = 0i32, pub z: i32 = 0i32 }

@derive(Copy, Eq, std.Json, core.HotState)
pub struct GridSpec {
    pub origin: core.V3 = core.V3 {}
    pub voxel_size: f32 = 0.25f32
    pub nx: u32 = 16u32
    pub ny: u32 = 16u32
    pub nz: u32 = 16u32
    /// Narrow-band clamp for uniform-brick collapse (>= 2.0 * voxel_size; 0 defaults to 4.0 * voxel_size).
    pub band_m: f32 = 0.0f32
}

@derive(Copy, Eq, std.Json, core.HotState)
pub struct VolumeLimits {
    pub max_logical_samples: u64 = 67_108_864u64
    pub max_active_bricks: u32 = 32_768u32
}

@derive(Copy, Eq)
pub enum BrickHint { Solid, Open, Mixed }

/// Evaluate an inline closure across all in-bounds samples (no coarse skipping).
pub fn Volume.build(spec: GridSpec, limits: VolumeLimits, eval: fn(core.V3) -> f32) -> Volume fails { core.Diagnostic }
/// Evaluate with a caller-supplied conservative AABB bound per 8^3 brick (skips guaranteed uniform bricks).
pub fn Volume.build_bounded(spec: GridSpec, limits: VolumeLimits, bound: fn(core.Aabb) -> BrickHint, eval: fn(core.V3) -> f32) -> Volume fails { core.Diagnostic }
/// Initialize a uniform volume (all solid `-band_m` or all open `+band_m`) for incremental stamping.
pub fn Volume.filled(spec: GridSpec, limits: VolumeLimits, solid: bool) -> Volume fails { core.Diagnostic }
```

### 3. Deterministic SDF Primitives, Smooth Blends, Noise & Stamping

All math uses `+ - * /`, `floor`, `min`/`max`, and `sqrt`—**zero `sin`/`cos`/`exp`/`log`**—eliminating cross-platform `libm` drift (consistent with `geo.scatter_poisson` in [ADR 0038](0038-procedural-geometry-and-parametric-layout.md) and checked across OSes via `compat/checks.toml` per [ADR 0054](0054-compatibility-matrix.md)):

- **Exact SDF primitives (`voxel`):** `sd_sphere`, `sd_box`, `sd_round_box`, `sd_capsule`, `sd_tapered_capsule`, `sd_cylinder`, `sd_torus`, `sd_plane`, and `sd_polyline_tube` (smooth or hard union of tapered capsules along a 3D spine). Invalid radii (`< 0`) or non-finite parameters fail with `voxel.bad_primitive`.
- **CSG & polynomial smooth blends (`k >= 0.0`):** `op_union`, `op_subtract`, `op_intersect`, `op_smooth_union(a, b, k)`, `op_smooth_subtract(a, b, k)`, `op_smooth_intersect(a, b, k)` using Inigo Quilez's quadratic polynomial `smin` (`h = max(k - |a - b|, 0) / k`, strictly bounded support `|a - b| < k`, exact hard `min` at `k == 0`).
- **Bit-deterministic 3D hash noise (`voxel`):** Integer lattice hash (SplitMix/XXHash-style mixing of `(seed, ix, iy, iz)`) + quintic fade `t³(t(6t - 15) + 10)` + fixed 12-direction gradient table: `value_noise_3d`, `gradient_noise_3d`, `fbm_3d` (+ exact `fbm_bound(octaves, gain)`), `ridged_3d`, and `domain_warp_3d`.
- **Bounded stamping (`Volume.stamp`):** Applies a typed `StampOp` (`@derive(std.Json, core.HotState)` — dual-parity code/TOML/JSON!) with `BlendMode { Union, Subtract, Intersect, SmoothUnion(f32), SmoothSubtract(f32) }` strictly over bricks overlapping `op.bounds() + k + voxel_size`, automatically re-collapsing any brick that becomes uniform. Games build a guaranteed route with `stamp` or `build_bounded`, then add seeded distortion inside a controlled amplitude envelope.

### 4. Surface Nets Extraction & Unified Render + Collision Geometry

#### Exact Cell-Ownership Bijection (Zero Chunk Seams, Zero Duplicate Quads)

Between `nx × ny × nz` samples lie `(nx - 1) × (ny - 1) × (nz - 1)` dual cells. Every interior sign-change grid edge is assigned to its **minimum adjacent cell `(cx, cy, cz)`**:

| Grid edge direction | Valid sample indices | 4 surrounding cells | Unique owner cell `(cx, cy, cz)` |
| --- | --- | --- | --- |
| **X-edge** `(x, y, z) → (x+1, y, z)` | `x ∈ [0, nx-2]`, `y ∈ [1, ny-2]`, `z ∈ [1, nz-2]` | `(x, y-1, z-1)`, `(x, y, z-1)`, `(x, y-1, z)`, `(x, y, z)` | `(x, y - 1, z - 1)` |
| **Y-edge** `(x, y, z) → (x, y+1, z)` | `x ∈ [1, nx-2]`, `y ∈ [0, ny-2]`, `z ∈ [1, nz-2]` | `(x-1, y, z-1)`, `(x, y, z-1)`, `(x-1, y, z)`, `(x, y, z)` | `(x - 1, y, z - 1)` |
| **Z-edge** `(x, y, z) → (x, y, z+1)` | `x ∈ [1, nx-2]`, `y ∈ [1, ny-2]`, `z ∈ [0, nz-2]` | `(x-1, y-1, z)`, `(x, y-1, z)`, `(x-1, y, z)`, `(x, y, z)` | `(x - 1, y - 1, z)` |

Because this mapping is a strict bijection over all interior edges:
- A chunk owning cells `[x0, x1) × [y0, y1) × [z0, z1)` emits every quad whose owner cell lies inside that range, reading cell vertices in `[x0, min(x1 + 1, nx - 1)) × [y0, min(y1 + 1, ny - 1)) × [z0, min(z1 + 1, nz - 1))` (a 1-cell positive halo) and central-difference gradients over a 1-sample halo (clamped at volume borders).
- Adjacent chunks compute shared boundary vertices from the **exact same 8 sample corners** in fixed edge order `0..12` (`t = clamp(va / (va - vb), 0, 1)`) and the **exact same 6-tap central-difference gradient**, guaranteeing **bit-for-bit identical positions and normals across chunk seams**—zero geometric cracks and zero lighting seams.

#### Winding, Diagonal Split, Normals, Degeneracy & Jolt `kMaxColliders` Compatibility

- **Winding:** Every quad is wound **CCW when viewed from the open (`d >= 0`) endpoint looking toward the solid (`d < 0`) endpoint**, matching both `packages/render` front-face culling and `packages/jolt` front-face collision.
- **Triangulation:** Each quad splits along its **shorter diagonal** (`dist_sq(v0, v2) <= dist_sq(v1, v3)` → `(v0, v1, v2), (v0, v2, v3)`, else `(v1, v2, v3), (v1, v3, v0)`), matching `geo`'s `put_quad` ([mesh.blood:96-105](../../packages/geo/src/mesh.blood#L96-L105)).
- **Normals (`NormalMode`):** Default **`FieldGradient`** (trilinearly interpolated 6-tap central-difference gradient of the scalar field, falling back to area-weighted face normal if `|∇d| < 1e-6`), with `SmoothFace` and `FlatFace` available for flat/faceted styles.
- **Unified render & collision surface:** Degenerate triangles (`geo`'s thinness threshold `height <= 1e-7 * longest`) are dropped **once** during extraction. `ExtractedMesh` holds the canonical `(positions, normals, cell_coords, indices)`:
  - **Collision:** `mesh.positions` and `mesh.indices` pass directly to `platform.Physics.add_triangle_mesh` with zero conversion or copies, and to `nav_bake.Solid { form: .Mesh, points, corners }` when walkable navmesh is desired.
  - **Render:** `mesh.to_mesh_builder(uv_mode, group)` / `mesh.to_gsm2(uv_mode, group)` builds a `geo.MeshBuilder` and encodes `GSM2`/`GSM3` bytes (`UvMode.None` keeps 100% shared vertices for world-space triplanar shaders; `UvMode.BoxProjected { scale_m }` projects world-space box UVs for `platform.Standard` / graybox shading; optional `paint_vertices(fn(V3, V3) -> core.Color)` writes linear `GSM3` vertex colors).
  - **Chunked render + welded collision (`extract_chunks` + `merge_welded`):** Games with larger volumes extract spatial chunks (`chunk_cells = 16` or `32`) for `platform.KeptPart` frustum/shadow culling, while calling **`merge_welded(chunks)`** to weld shared boundary vertices by exact integer `IV3` cell coordinate into **1 (or `<= 16` coarse) Jolt `TriangleMesh` collider(s)**. This simultaneously respects Jolt's `kMaxColliders = 256` cap AND preserves Jolt's `mEnhancedInternalEdgeRemoval` across every chunk seam (preventing ghost collisions where chunks meet).
- **Non-manifold pinches:** Naive Surface Nets places 1 vertex per active cell; diagonal saddle configurations are counted and reported in `ExtractStats.pinch_cells` and `non_manifold_edges`. `interior_open_edges` must always be `0` (verified by tests); `boundary_open_edges` reports openings where a passage exits the volume boundary (such as a sinkhole skylight).

```blood
@derive(Copy, Eq, std.Json, core.HotState)
pub enum NormalMode { FieldGradient, SmoothFace, FlatFace }

@derive(Copy, Eq, std.Json, core.HotState)
pub enum UvMode { None, BoxProjected { scale_m: f32 = 1.0f32 } }

@derive(Copy, Eq, std.Json, core.HotState)
pub struct ExtractOptions {
    pub normals: NormalMode = .FieldGradient
    pub group: geo.Group = .Outlined
}

pub struct ExtractedMesh {
    pub positions: Vec<core.V3> = []
    pub normals: Vec<core.V3> = []
    /// Originating dual cell for each vertex (enables exact O(V) seam welding and SurfaceIndex building).
    pub cells: Vec<IV3> = []
    pub indices: Vec<u32> = []
    pub stats: ExtractStats = ExtractStats {}
}

pub struct ChunkMesh { pub coord: IV3, pub bounds: core.Aabb, pub mesh: ExtractedMesh }

pub fn extract_mesh(v: Volume, opts: ExtractOptions) -> ExtractedMesh
pub fn extract_chunks(v: Volume, chunk_cells: u32, opts: ExtractOptions) -> Vec<ChunkMesh> fails { core.Diagnostic }
/// Welds chunk boundary vertices by exact IV3 cell coord into one seamless collision mesh.
pub fn merge_welded(chunks: [ChunkMesh]) -> ExtractedMesh
pub fn ExtractedMesh.to_mesh_builder(m: ExtractedMesh, uv: UvMode) -> geo.MeshBuilder
pub fn ExtractedMesh.to_gsm2(m: ExtractedMesh, uv: UvMode) -> Vec<u8> fails { core.Diagnostic }
```

### 5. Volumetric Spatial Queries, Clearance & Connectivity Verification

All runtime query calls are **Ring 0, deterministic, and zero-allocation (`@budget(max_heap_allocs: 0)`)**:

1. **Field queries on `Volume`:**
   - `Volume.contains(p: core.V3) -> bool`
   - `Volume.sample(p: core.V3) -> f32` (trilinear interpolation; clamped at grid boundary)
   - `Volume.normal(p: core.V3) -> core.V3` (unit central-difference gradient of trilinear field)
   - `Volume.is_solid(p: core.V3) -> bool` (`sample(p) < 0.0f32`)
   - `Volume.nearest_surface(p: core.V3, max_iters: u32) -> Option<SurfacePoint>` (gradient projection onto `d == 0` for snapping anchors/markers onto walls)
   - `Volume.raycast(ray: core.Ray, max_t: f32) -> Option<RayHit>`: **exact 3D Amanatides-Woo DDA** skipping uniform bricks in 8-voxel jumps, running 10-step bracketed bisection on the trilinear interpolant inside any sign-straddling cell (immune to non-Lipschitz noise/distortion, never overshoots thin overhangs!).
   - `Volume.is_line_clear(a: core.V3, b: core.V3) -> bool` (line-of-sight occlusion through solid rock)
   - `Volume.vertical_spans_into(x: f32, z: f32, mut out: Vec<OpenSpan>)`: writes every stacked `(floor_y, floor_normal, ceiling_y, ceiling_normal)` open interval at `(x, z)` into caller-owned `out` (zero alloc once reserved), replacing height queries wherever overhangs or stacked passages exist.

2. **Exact surface-backed index (`SurfaceIndex`, built from `Volume` + `ExtractedMesh`):**
   - Because Surface Nets emits each triangle from a known active cell `(cx, cy, cz)`, `SurfaceIndex` stores a compact brick-sparse cell-to-triangle offset table (`cell -> [first_tri .. first_tri + count]`).
   - **`SurfaceIndex.raycast(ray, max_t) -> Option<RayHit>`:** DDA over active cells testing only the exact extracted triangles in each visited cell (Möller–Trumbore, front-face CCW) — agrees to floating-point precision with both the visible `GSM2` mesh and Jolt's `TriangleMesh`!
   - **`SurfaceIndex.sphere_clearance(center: core.V3, max_radius: f32) -> f32`** and **`capsule_clearance(a: core.V3, b: core.V3, max_radius: f32) -> f32`**: checks exact point-to-triangle / segment-to-triangle distance over active cells within `ceil(max_radius / voxel_size)` cells (plus `Volume.is_solid` check so a point fully buried inside solid rock returns `0.0`, never `max_radius`!). Zero allocations.

3. **Conservative `ClearanceGrid` & Route Connectivity Verification:**
   - `ClearanceGrid.build(v: Volume, max_clearance_m: f32) -> ClearanceGrid`: runs a separable 3D Euclidean Distance Transform ([Felzenszwalb & Huttenlocher 2012](https://theoryofcomputing.org/articles/v008a019/)) over bricks within `ceil(max_clearance_m / (8 * voxel_size)) + 1` of any active/solid brick (distant open bricks collapse to `Uniform(max_clearance_m)`), producing a conservative lower-bound clearance per cell (`D_edt - 0.5 * sqrt(3) * voxel_size`) AND an optimistic upper bound (`D_edt + 0.5 * sqrt(3) * voxel_size`).
   - **`check_connected(v, clearance, surface_opt, start, goal, probe, mode) -> ConnectivityReport`:**
     - `probe`: `ClearanceProbe.Sphere { radius }` or `ClearanceProbe.Capsule { radius, height }` (vertical capsule standing at `y`, segment `[y + r, y + height - r]`).
     - `mode`: `ConnectivityMode.Free3D` (26-connected 3D volume for swimming/submarines) or `ConnectivityMode.Grounded { max_step_m, max_slope_deg }` (bipedal walking along floor surfaces beneath clear capsule columns).
     - Runs deterministic 3D A* over grid cells: cells with `conservative >= r` pass in O(1); cells with `optimistic < r` reject in O(1); only borderline cells (`r - margin <= d < r + margin`) run exact `SurfaceIndex.capsule_clearance` / `sphere_clearance` (when `surface_opt` is provided; without `surface_opt`, falls back strictly to the conservative bound).
     - Returns `ConnectivityReport { connected, start_clear, goal_clear, visited_cells, path_length_m, min_clearance_m, narrowest_point, blocked_at, path: Vec<core.V3> }` so generators can reject or surgically widen the exact bottleneck (`blocked_at` / `narrowest_point`) on a bad seed.

### 6. Compact Binary Persistence (`SGVOX01`, Slice 4)

Persisted volumes (loaded through existing `assets.Kind.Data` as `*.data.vox`, requiring zero changes to `packages/cook` or `packages/assets`!) use a self-checking little-endian format matching `SGNAVL01` ([level.blood:104-159](../../packages/nav/src/level.blood#L104-L159)):

| Offset | Field | Meaning |
| --- | --- | --- |
| `0..8` | `magic` | `"SGVOXL01"` |
| `8..12` | `flags` | Bit 0: `1` = `i16` narrow-band quantized (`[-band_m, +band_m] -> [-32767, +32767]`), `0` = raw `f32`. Unknown bits refused (`voxel.bad_format`). |
| `12..24` | `origin` | `3 × f32` metres |
| `24..28` | `voxel_size` | `f32` metres |
| `28..40` | `dims` | `nx, ny, nz: 3 × u32` |
| `40..44` | `band_m` | `f32` narrow-band half-width |
| `44..48` | `active_bricks` | `u32` count of dense `8³` bricks following the table |
| `48..52` | `payload_bytes` | `u32` byte length of table + bricks |
| `52..56` | `crc32` | `std.hash.crc32` over `payload` |
| `56..` | `payload` | `bx * by * bz × u32` brick table (`0` open, `1` solid, `2 + k` dense) followed by `active_bricks × 512` samples (`i16` or `f32`) |

For a `256 × 128 × 256` cave with 15% active bricks (`~2,450` bricks) in `i16` mode (`band_m = 1.0 m` → `0.03 mm` quantization step), the uncompressed file is ~2.5 MiB (before `.patty` pack compression). `Volume.decode` validates magic, flags, CRC32, dimensions against `VolumeLimits`, every brick index, exact byte length, and finiteness of all `f32` values.

### 7. Built-In Observability

- **Structured stats (`@derive(std.Json)` + `.format()`):** `VolumeStats` (brick counts, active ratio, memory bytes, value range), `ExtractStats` (vertices, triangles, dropped degenerates, interior/boundary open edges, pinch cells, non-manifold edges, non-empty chunks, `Aabb`), and `ConnectivityReport`.
- **Debug overlay lines (`Vec<geo.LineSegment>`):** `volume.debug_bounds_lines()` (AABB + active brick wireframes), `volume.debug_slice_lines(axis, index)` (2D cross-section isoline + solid grid), `report.debug_path_lines()` (verified route + narrowest clearance ring). Ring 1 callers forward `geo.LineSegment` directly to `platform.DebugLine`.
- **2D slice probes:** `volume.slice_ascii(axis, index) -> str` for terminal/unit-test inspection, and `volume.slice_rgba(axis, index, mut out: [u8])` writing signed-distance heatmaps + zero isoline into a caller pixel buffer for visual contact sheets via `packages/observe`.

## Rollout

| Slice | Scope / files | Needs | Acceptance proof | State |
| --- | --- | --- | --- | --- |
| 1. Core volume, SDF/noise & Surface Nets | New `packages/voxel` (`GridSpec`, `Volume`, `8³` sparse bricks, SDF primitives, polynomial smooth blends, hash 3D noise, `StampOp`, Surface Nets `extract_mesh`, `to_mesh_builder`/`to_gsm2`, `VolumeStats`, `ExtractStats`); update `workspace.blood`, `packages/cli/src/rules.blood` (`RING_0`), `AGENTS.md`, `docs/ARCHITECTURE.md`, `compat/checks.toml` | User accepts ADR 0113 | Unit & property tests: sphere/box/capsule/torus/overhang/stacked-passage volumes extract with `interior_open_edges == 0`, exact CCW outward normals (`dot(face_normal, radial) > 0`), `geo.MeshBuilder.validate()` and `render.check_mesh` pass; non-multiple-of-8 dims and uniform empty/solid volumes handled cleanly; `NaN`/`Inf` and over-limit specs fail with structured `core.Diagnostic`; shuffled stamp order or repeated runs produce bit-identical bytes (pinned checksum in `compat/checks.toml`); `sausage check` passes Ring 0 rules (`caps: []`, zero `std.perf`/`std.sync`). | planned |
| 2. Chunked extraction, Jolt welding & visual/physics proof | `extract_chunks`, `merge_welded`, `UvMode.BoxProjected`, `paint_vertices`, debug lines (`debug_bounds_lines`, `debug_slice_lines`), slice probes (`slice_ascii`, `slice_rgba`); `examples/voxel_proof` rendering a seeded stacked-passage cave + arch via `KeptPart` chunks and running Jolt capsule walks & raycasts against the single welded `TriangleMesh` collider | Slice 1 | Chunked extraction matches monolithic `extract_mesh` triangle-for-triangle with 0 cracks and bit-identical boundary positions/normals; `merge_welded` produces 1 welded collider (`interior_open_edges == 0`) well below `kMaxColliders = 256`; Jolt sphere/capsule slides across chunk seams without ghost-collision snags; Jolt rays match visible triangles within `< 1 mm`; `examples/voxel_proof` renders a labelled multi-view PNG sheet and measures cold generation + extraction time on `128×64×128` and `256×128×256` volumes. | planned |
| 3. Spatial queries, `SurfaceIndex`, clearance & connectivity | `Volume.sample`/`normal`/`is_solid`/`nearest_surface`/`raycast`/`is_line_clear`/`vertical_spans_into`; `SurfaceIndex` (cell-indexed exact triangle raycast, `sphere_clearance`, `capsule_clearance`); `ClearanceGrid` (sparse-band separable 3D EDT); `check_connected` (`Free3D` + `Grounded`) and `ConnectivityReport` | Slice 1 | `@budget(max_heap_allocs: 0)` passes on all runtime queries (`sample`, `normal`, `raycast`, `is_line_clear`, `nearest_surface`, `vertical_spans_into`, `SurfaceIndex.raycast`, `sphere_clearance`, `capsule_clearance`); DDA `raycast` never overshoots a `0.5`-voxel wall even with `4×` gradient distortion; `vertical_spans_into` reports both stacked passages at one `(x, z)`; `check_connected` accepts open tunnels and rejects a deliberately pinched overhang (`clearance = r - 5 cm`) reporting `blocked_at` within 1 voxel of the pinch; `SurfaceIndex.raycast` agrees with Jolt `Cast` rays on 1,000 random rays against the cave/arch mesh. | planned |
| 4. Binary codec (`SGVOX01`) & steppable cursors | `Volume.encode`/`decode` (`f32` and `i16` narrow-band, CRC32, hostile-input tests); plain-`u32` brick-stepped `BuildStepper` and `ExtractStepper` (compatible with `jobs.WorkBudget` without depending on `packages/jobs`); `sausage guide voxel` + `bun tools/sync_guides.ts` | Slices 2, 3 | Round-trip tests verify `f32` bit-identity and `i16` max error `<= band_m / 32767`; hostile fuzz/mangled byte tests (bad magic, bad CRC, unknown flags, over-limit dims, bad brick index, truncated/trailing bytes, `NaN`) all return structured `core.Diagnostic` without panic; stepped build/extract produces bit-identical `Volume` and `ExtractedMesh` to one-shot calls across arbitrary step budgets (`1`, `7`, `64`, `u32::MAX`). | planned |
| 5. Later (deferred until measured trigger) | Multi-resolution LOD / streaming residency, runtime incremental re-meshing/excavation, multi-component saddle vertex-splitting, or Dual Contouring sharp-feature extractor | Measured bottleneck on a real game | New ADR or amendment backed by measured memory, load-time, or frame-time data. | deferred |

## Alternatives considered

- **Marching Cubes / Transvoxel:** Larger 256-entry (plus 512 transition) lookup tables, ~30–50% higher triangle count for the same resolution, and transition-mesh complexity we do not need for bounded static caves and arches.
- **Dual Contouring (QEF + Hermite data):** Preserves razor-sharp edges, but requires storing per-edge Hermite normals, complex QEF linear solvers that can push vertices out of cells, and manifold stitching—high cost for organic rock/reef surfaces.
- **Extend `packages/geo` directly instead of adding `packages/voxel`:** `packages/geo` focuses on explicit boundary-representation meshes and 2D parametric layout ([ADR 0038](0038-procedural-geometry-and-parametric-layout.md)); adding 3D volumetric grids, noise, EDT clearance, and 3D A* connectivity would bloat `geo` for games that only need prisms, paths, and sweeps.
- **Use Jolt physics queries alone (no Ring 0 spatial queries):** Forces Ring 2 FFI (`packages/jolt`) into pure Ring 0 generation, seed validation, and unit tests, breaking Three-Ring isolation (Hard Invariant #2) and making seed-repair loops impossible inside `sim/` or headless generators without spinning up a physics world.
- **Wrap a C++ library (OpenVDB / FastNoise2):** Violates Ring 0 (`caps: []`, zero FFI), adds cross-platform static-library build/licensing overhead (`tools/build_deps.ts`), and blocks pure-Blood deterministic simulation use.
- **One Jolt `TriangleMesh` collider per render chunk:** Directly collides with Jolt's `kMaxColliders = 256` ([jolt_shim.cpp:55](../../packages/jolt/csrc/jolt_shim.cpp#L55)) on medium-sized caves and creates unwelded seam edges that trigger ghost collisions.

## Limits & risks

- **Pre-mortem — slow pure-Blood evaluation on large caves:** *A `256 × 128 × 256` cave with multi-octave FBM noise takes 3+ seconds to generate in Blood, making seed iteration painful.* **Mitigation:** Brick-sparse `build_bounded` skips the 80–90% of bricks far from the surface (evaluated only where coarse SDF bounds cross zero), Slice 2 measures real release timings on `128×64×128` and `256×128×256` volumes before committing to higher resolutions, and Slice 4 provides `BuildStepper` + `SGVOX01` offline caching.
- **Pre-mortem — noisy distortion seals a passage or fools clearance:** *Adding rock relief after carving a guaranteed route narrows a low overhang below player capsule height, or non-unit gradients make `d(p) >= r` falsely pass.* **Mitigation:** Never rely on raw `d(p)` for clearance or sphere-tracing; `Volume.raycast` uses exact DDA, `ClearanceGrid` uses a conservative Euclidean Distance Transform, and `check_connected` refines borderline cells against exact `SurfaceIndex` triangles, reporting `blocked_at` so the generator can reject or locally widen the route.
- **Pre-mortem — visible lighting seams or physics snags at chunk boundaries:** *Chunked rendering shows normal seams along `16³` borders or a player capsule catches on chunk seams.* **Mitigation:** 1-cell positive halo + 1-sample gradient halo produces bit-identical positions and `FieldGradient` normals across chunk edges, and `merge_welded` welds shared boundary vertices by exact `IV3` cell coord into one Jolt `TriangleMesh` so `mEnhancedInternalEdgeRemoval` smooths every edge.
- **Rounded sharp features & saddle pinches:** Naive Surface Nets rounds sharp 90° edges (features smaller than ~`1.5 × voxel_size` round or vanish) and emits 1 vertex per active cell, so diagonal saddles create pinched non-manifold vertices (reported in `ExtractStats.pinch_cells` / `non_manifold_edges`). Games needing razor-sharp architectural geometry should use `packages/geo` or scene props alongside the voxel volume.
- **Grid-discretized connectivity:** `check_connected` searches voxel cell centers, so a narrow passage whose valid capsule centerline weaves strictly *between* cell centers by less than `0.5 × voxel_size` can be conservatively rejected (false negative—never a false positive). Choosing `voxel_size <= 0.5 * agent_radius` keeps this margin small.
- **No runtime excavation or streaming LOD in v1:** Mutating a single voxel requires re-extracting affected chunks and rebuilding the Jolt `TriangleMesh` collider (~55 ms for 100K triangles); streaming or dynamic digging requires a follow-up ADR once measured.
- **Cross-platform FMA determinism:** Polynomial/hash math avoids `sin`/`cos`/`exp`, but CPU fused multiply-add contraction differences between x86-64 AVX2 and ARM64 are unverified in Blood 0.0.25 until checked by the Slice 1 checksum in `compat/checks.toml`.

## As built
