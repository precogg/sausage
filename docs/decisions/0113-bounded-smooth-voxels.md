# ADR 0113: Bounded Smooth Voxel Volumes, Surface Nets Extraction, and Volumetric Spatial Queries (`packages/voxel`)

- **Date:** 2026-12-28
- **Status:** Proposed
- **Builds on:** [ADR 0001](0001-three-ring-workspace-and-dependencies.md), [ADR 0032](0032-core-math-geometry-and-rng.md), [ADR 0038](0038-procedural-geometry-and-parametric-layout.md), [ADR 0040](0040-physics-shapes-kinematic-motion-and-colliders.md), [ADR 0043](0043-show-and-data-assets.md), [ADR 0047](0047-kept-meshes-and-poses-on-the-gpu.md), [ADR 0054](0054-compatibility-matrix.md), [ADR 0074](0074-core-and-optional-modules.md), [ADR 0092](0092-how-we-write-adrs.md), [ADR 0096](0096-navmesh-from-3d-scenes.md), [ADR 0100](0100-jobs-and-effort-budgeting.md)

## Open questions

1. **Brick-sparse (`8³` bricks with uniform collapse) vs. flat dense `Vec<f32>` for `Volume` storage?** A flat dense array is simpler to index, but a `256 × 128 × 256` volume (`64 m × 32 m × 64 m` at `0.25 m`) uses 32 MiB of `f32` samples and forces extraction and raycasting to scan every interior rock and open-air cell. Brick-sparse (`8³`) adds a brick table and neighbor-halo reads, targeting roughly 4–8× lower memory and extraction work on surface-dominated caves and arches (hypothesis to be measured in Slice 2) while mapping directly to `SGVOXL01` serialization. *(Recommended: brick-sparse `8³` with uniform collapse over clamped narrow-band values and optional certified coarse-bound skipping during evaluation.)*
2. **Should `packages/voxel` depend on `packages/geo` (Ring 0, Optional) or only `packages/core`?** Depending on `packages/geo` reuses `geo.MeshBuilder`, `to_gsm2()`, `project_box()`, `MeshStats`, and `geo.LineSegment` while staying strictly Ring 0 (`caps: []`, zero FFI). Depending only on `packages/core` avoids pulling `geo` into physics-only tools at the cost of duplicating `GSM2`/`GSM3` encoding or adding a glue package. *(Recommended: depend on `packages/core` and `packages/geo`.)*
3. **Should the compact binary codec (`SGVOXL01`, loaded via existing `.data.*` / `assets.Kind.Data`) land in Slice 4, or earlier?** Offline-baked caves/arches need `.mesh` (already supported by `sausage cook`) plus `SGVOXL01` so the shipping `app/` can run Ring 0 spatial queries without linking generation recipes; small seeded levels can also generate at load time. *(Recommended: settle the `SGVOXL01` wire format in this ADR and build it in Slice 4 once Slices 1–3 prove extraction, query correctness, and real timings on test chambers and arches.)*
4. **Provide both field-backed queries (`Volume.raycast`, `Volume.sample`) AND exact triangle-backed queries (`SurfaceIndex` built from `ExtractedMesh`)?** Field-only queries need no mesh memory, but on distorted SDFs the trilinear isosurface can differ from the Surface Nets mesh by over `0.4` voxels in extreme corners. `SurfaceIndex` indexes the emitted triangles by owner cell so raycasts, clearance checks, and connectivity refinement match the visible and Jolt triangles exactly (estimated ~2–6 MiB for a 100K-triangle cave). *(Recommended: provide both, with `SurfaceIndex` optional and built on demand from `ExtractedMesh`.)*
5. **Include brick-stepped multi-tick cursors (`step(max_bricks: u32, ...)`) in Slice 4 without depending on `packages/jobs`?** Following [ADR 0100](0100-jobs-and-effort-budgeting.md)'s `nav.PathCursor` / `SceneSpawnStepper` pattern, plain-`u32` steppers let games build or extract a seeded volume across loading frames without hitching, while simple callers use one-shot `Volume.build` / `extract_mesh`. *(Recommended: yes, in Slice 4.)*

## Context

### Problem & driving use cases

Sausage currently builds procedural 3D geometry via `packages/geo` ([ADR 0038](0038-procedural-geometry-and-parametric-layout.md))—extruded profiles, lathes, sweeps, and 2D/2.5D parametric layouts—and static collision via `TriangleMesh` and `Heightfield` in `packages/jolt` ([ADR 0040](0040-physics-shapes-kinematic-motion-and-colliders.md)). Neither heightfields nor `geo`'s explicit 2D-profile sweeps handle organic 3D volumetric spaces with true overhangs, stacked passages (a route passing directly beneath another passage), stone arches, or smooth volumetric blending:

- **Subterranean caves & flooded passages:** A seeded cave needs a guaranteed navigable route shaped with swept cuts, smooth unions, and deterministic 3D distortion; unified render and collision geometry extracted from one surface; full player-volume (capsule) connectivity validation across dry and submerged segments so detail never closes a passage; surface ray/clearance queries where a floor and an overhead shelf coexist at one `(x, z)`; and closed rock ceilings that block directional sunlight and lamp beams.
- **Underwater arches & shelves:** A stone arch over a seabed needs the same 3D volumetric queries: verifying that an arbitrary-orientation probe (submarine or swimming creature) clears the opening, anchoring props/vegetation to surface normals, and testing line-of-sight occlusion through solid rock.

Both use cases need **bounded smooth scalar fields** (not infinite streaming worlds or runtime excavation) and **strict game-agnostic separation**: the engine owns volume storage, deterministic SDF/noise primitives, isosurface extraction, and spatial/clearance queries, while each game owns passage layouts, geology, shading, and visual recipes.

### Code-verified ground truth in Sausage today

Inspecting the current repository establishes eight constraints that shape this design:

1. **Ring 0 boundaries ([rules.blood](../../packages/cli/src/rules.blood), [rules_tests.blood](../../packages/cli/src/rules_tests.blood)):** `cli.RING_0` currently lists 7 packages (`[str; 7] = ["core", "world", "time", "geo", "nav", "nav_bake", "jobs"]`, [rules.blood:7](../../packages/cli/src/rules.blood#L7)). `sausage check` and `rules_tests.blood:133-143` enforce `caps: []`, `!ffi`, zero `std.perf`/`std.sync`/`effort` in non-test sources, and Ring 0 packages depending only on other Ring 0 packages. Adding `packages/voxel` requires updating `RING_0` to `[str; 8]`, `AGENTS.md` Hard Invariant #2, and the `rings` topic in [guide.blood:21](../../packages/cli/src/guide.blood#L21).
2. **Mesh format (`GSM2`/`GSM3`/`GSM4`, [gsm2.blood](../../packages/geo/src/gsm2.blood), [mesh.blood](../../packages/render/src/mesh.blood)):** Rendered meshes use **32-bit unsigned indices (`u32`)**, 52-byte (`GSM2`) or 60-byte (`GSM3`/`GSM4`, adding 4×`u16` linear RGBA vertex color) vertices. `geo.MeshBuilder` ([packages/geo/src/mesh.blood](../../packages/geo/src/mesh.blood)) has fallible `add_triangle` ([mesh.blood:76](../../packages/geo/src/mesh.blood#L76)) and `project_box` ([uv.blood:38](../../packages/geo/src/uv.blood#L38)), private `put_quad` (with `0.999` shorter-diagonal tie bias, [mesh.blood:106-116](../../packages/geo/src/mesh.blood#L106-L116)), private `is_thin` (`height <= 1e-7 * longest`, [mesh.blood:142-151](../../packages/geo/src/mesh.blood#L142-L151)), and `bad_shell_edges` ([normals.blood:54-74](../../packages/geo/src/normals.blood#L54-L74)). `assets.Kind.Mesh` cooks `.mesh` files via `render.check_mesh` ([kinds.blood:77](../../packages/cook/src/kinds.blood#L77)), and `assets.Kind.Data` passes `.data.*` files through unchanged ([assets/kinds.blood:60-66](../../packages/assets/src/kinds.blood#L60-L66)).
3. **Frustum & shadow culling via `KeptPart` ([platform/kept.blood](../../packages/platform/src/kept.blood), [render/kept.blood](../../packages/render/src/kept.blood)):** Static meshes registered via `Render.keep_meshes` (backed by private `KeptSet` in [render/kept.blood:33](../../packages/render/src/kept.blood#L33)) are frustum-culled and shadow-cascade-culled **per `KeptPart`** (bounding sphere computed in [part_of](../../packages/render/src/kept.blood#L193); one GPU buffer holds up to `MOST_BYTES = 2 GiB`). Chunked render meshes map directly onto `KeptPart` with zero renderer changes.
4. **Shadow culling on cave ceilings ([pipelines.blood](../../packages/render/src/pipelines.blood)):** `mesh_shadow[0]` uses `cull: .Back`, while `mesh_shadow[1]` (`MAT_DOUBLE_SIDED`) uses `cull: .None` ([pipelines.blood:165, 196-198](../../packages/render/src/pipelines.blood#L196-L198)). Because an uncapped cave carved inside solid rock has only inward-facing ceiling triangles, directional sunlight from above passes straight through single-sided ceiling back-faces unless either the outer solid border is capped or the material sets `MAT_DOUBLE_SIDED`.
5. **Jolt `TriangleMesh` collider cap, quantization & edge removal ([jolt_shim.cpp](../../packages/jolt/csrc/jolt_shim.cpp), [colliders.h](../../packages/jolt/csrc/colliders.h), [ADR 0040](0040-physics-shapes-kinematic-motion-and-colliders.md)):**
   - **`kMaxColliders = 256`** ([jolt_shim.cpp:55](../../packages/jolt/csrc/jolt_shim.cpp#L55)) and `kMaxBodies = 2048` ([jolt_shim.cpp:53](../../packages/jolt/csrc/jolt_shim.cpp#L53)). Registering one Jolt collider per `16³` chunk of a `256 × 128 × 256` volume (`400+` non-empty chunks) would exhaust `kMaxColliders` (`physics.colliders_full`).
   - `colliders.h:90-99` copies `([core.V3], [u32])` into `JPH::MeshShapeSettings`, which requires **CCW front-face winding**, quantizes vertices into 21-bit local coordinates and drops quantized degenerates (`MeshShape.cpp:95`), and builds an internal BVH (ADR 0040 measured a 100,352-triangle `TriangleMesh` at 55 ms build and 0.02 ms / 24 KiB light snapshot save).
   - `jolt_shim.cpp:732` enables `mEnhancedInternalEdgeRemoval = true` on `TriangleMesh` bodies, which only recognizes shared edges **within the same `MeshShape`** (`vendor/src/JoltPhysics/Docs/Architecture.md:699-701`). Unwelded or separate chunk colliders expose active seam edges that cause ghost-collision snags.
   - `Physics.add_triangle_mesh` deduplicates by 128-bit content hash, making reload idempotent.
6. **Surface shading & triplanar readiness ([pbr.part.saus.wgsl](../../shaders/pbr.part.saus.wgsl), [mesh_io.part.saus.wgsl](../../shaders/mesh_io.part.saus.wgsl)):** Every surface shader receives centroid-interpolated `s.world`, `s.normal`, `s.uv`, `s.uv2`, and linear `s.color`. Built-in `Standard` derives tangent space from `dpdx(s.world)` / `dpdx(s.uv)` and falls back to the geometric normal when UVs collapse (`det == 0`, [pbr.part.saus.wgsl:12-23](../../shaders/pbr.part.saus.wgsl#L12-L23)); custom `.saus.wgsl` triplanar shaders project directly from `s.world` and `s.normal`.
7. **Navigation bridge (`packages/nav_bake`, [nav_bake/level.blood](../../packages/nav_bake/src/level.blood)):** `nav_bake.Solid { form: .Mesh, points, corners }` accepts plain `Vec<core.V3>` + `Vec<u32>` with all vertex coordinates within `±16_384 m` ([level.blood:79](../../packages/nav_bake/src/level.blood#L79)).
8. **Blood language & reload semantics ([geo/uv.blood](../../packages/geo/src/uv.blood), [core/hot_state.blood](../../packages/core/src/hot_state.blood), [nav/level.blood](../../packages/nav/src/level.blood), [cli/glue.blood](../../packages/cli/src/glue.blood)):**
   - Capturing closures in Blood 0.0.25 use **`A -> B`** (as in [uv.blood:14](../../packages/geo/src/uv.blood#L14)); `fn(A) -> B` accepts only non-capturing function pointers. Closures are second-class and cannot be stored in structs.
   - `@derive(core.HotState)` forbids fixed-size arrays and requires every field type to implement `HotState` ([hot_state.blood:491-518](../../packages/core/src/hot_state.blood#L491-L518)); `geo.Group` currently derives only `Copy, Eq, std.Json` ([mesh.blood:7](../../packages/geo/src/mesh.blood#L7)).
   - Under `sausage dev`, DVR rewind restores `GameState` without rerunning `on_reload` unless the show is recreated; games synchronize `Show` caches in `on_rewind` ([ADR 0043](0043-show-and-data-assets.md), [glue.blood:237-244](../../packages/cli/src/glue.blood#L237-L244)).
   - Ring 0 binary codecs (`SGNAVL01`) use 8-byte ASCII magic + `std.hash.crc32` ([nav/level.blood:104-159](../../packages/nav/src/level.blood#L104-L159)).

### What other engines do, what breaks, and what Sausage adopts or rejects

| Engine / Library | Approach | What developers actually use, avoid, and complain about | Sausage's stance |
| --- | --- | --- | --- |
| **Naive Surface Nets** ([Gibson 1998](https://www.merl.com/publications/TR98-24), [0fps.net](https://0fps.net/2012/07/12/smooth-voxel-terrain-part-2/), [fast-surface-nets-rs](https://github.com/bonsairobo/fast-surface-nets-rs)) | Dual method: 1 vertex per active cell at mean edge zero-crossing; quads across sign-change edges; padded chunk halo + gradient normals | **Used for** smooth organic caves/terrain: fewer triangles than Marching Cubes, no 256-case lookup tables, clean chunk stitching. **Complaints:** rounds sharp corners; naive Laplacian smoothing shrinks passages and cracks seams; diagonal saddles create pinched non-manifold vertices (fixed in VTK via vertex splitting, [vtkSurfaceNets3D](https://vtk.org/doc/nightly/html/classvtkSurfaceNets3D.html)); multi-resolution LOD stitching is painful. | **Adopt** Surface Nets with canonical cyclic quad ordering, orientation-validated diagonal splitting, position welding before degenerate drop, and gradient normals. **Reject** naive Laplacian smoothing and v1 LOD stitching; report pinch/non-manifold counts. |
| **Marching Cubes & Transvoxel** ([Transvoxel](https://transvoxel.org/), [godot_voxel](https://github.com/Zylann/godot_voxel)) | Primal edge vertices + transition cells for LOD seams; 8/16-bit SDF channels | **Used for** infinite LOD terrain in Godot (`VoxelLodTerrain`). **Complaints:** 8-bit SDFs cause terracing/normal banding; reverse-SDF sign bugs and non-unit gradients break edits/queries; Transvoxel tables are opaque with async LOD normal/crack artifacts; C++ module builds hurt CI; synchronous concave physics bakes stall play. | **Adopt** `f32` in-memory + sign-preserving `i16` narrow-band persistence (never `i8`), explicit sign convention (`< 0` solid), and pure-Blood zero-FFI packaging. **Reject** Transvoxel/LOD until a measured bottleneck demands it. |
| **Dual Contouring** ([Ju et al. 2002](https://www.cs.rice.edu/~jwarren/papers/dualcontour.pdf)) | Dual QEF solver over Hermite edge intersections + normals | **Used for** sharp cliffs/CSG mixed with smooth terrain. **Complaints:** high complexity, numerical QEF instability (vertices escaping cells), heavy Hermite memory overhead, and complex manifold stitching. | **Reject for v1.** Organic rock/reef surfaces do not require Hermite creases; architecture stays extensible for a future QEF extractor. |
| **Unreal Voxel Plugin** ([voxelplugin.com](https://voxelplugin.com/)) | Chunked smooth SDF + node graph + async collision cooking + multi-material splatting | **Used for** destructible caves and large terrains. **Complaints:** runtime digging causes CPU/collision hitches; multi-material sections multiply draw calls; triplanar shader cost; netcode replication of arbitrary edits is hard. | **Adopt** single-material world-space triplanar + unified render/collision extraction. **Reject** runtime excavation, visual node graphs, and multi-material chunk splitting in v1. |
| **OpenVDB / NanoVDB** ([openvdb.org](https://www.openvdb.org/)) | Hierarchical sparse B+ trees (`8³`–`32³` leaf bricks) for narrow-band level sets | **Used for** sparse memory layout when 80–90% of a volume is uniform. **Complaints:** C++ dependency, VFX focus; NanoVDB locks GPU topology read-only. | **Adopt** flat 1-level sparse `8³` narrow-band bricks in pure Blood. **Reject** C++ VDB dependencies. |
| **Inigo Quilez SDFs & Distance Transforms** ([distfunctions](https://iquilezles.org/articles/distfunctions/), [smin](https://iquilezles.org/articles/smin/), [Felzenszwalb & Huttenlocher 2012](https://theoryofcomputing.org/articles/v008a019/)) | Exact analytical SDF primitives + polynomial smooth blends (`smin`); separable `O(N)` Euclidean Distance Transform (EDT) | **Used universally** for procedural caves, arches, and clearance checks. **Pitfall:** adding noise/warps breaks `|∇d| = 1`, so naive sphere-tracing overshoots thin walls and raw `d(p) >= r` misreports clearance. | **Adopt** exact primitives + polynomial `smin` (zero trig/exp, bounded support) + exact cubic-isolated DDA raycasting + cell-seeded conservative EDT refined by exact `SurfaceIndex` triangle checks. |

**Where evidence is thin:** Blood 0.0.25 release-build throughput of pure-Blood 3D hash FBM evaluation, Surface Nets extraction, and 3D EDT on `128×64×128` and `256×128×256` volumes has not been measured yet (memory savings and generation budgets are hypotheses/targets until Slice 2 measures them). Cross-platform bit-identity of `f32` math across Linux x86-64, Windows x86-64, and macOS arm64 (FMA contraction) is untested until checked in `compat/checks.toml`.

## Decision

### 1. Package Boundary, Rings, Module Tier, Reload & Invalidation

| Property | Choice |
| --- | --- |
| **Package** | `packages/voxel` (new) |
| **Ring** | **Ring 0** (`caps: []`, zero `needs`, zero FFI, zero `std.perf`, zero `std.sync`, zero `effort`). Depends only on `packages/core` and `packages/geo`. Added to `cli.RING_0` (`[str; 8]` in [rules.blood:7](../../packages/cli/src/rules.blood#L7)), `AGENTS.md` Hard Invariant #2, and `rings` in [guide.blood:21](../../packages/cli/src/guide.blood#L21). |
| **Module tier ([ADR 0074](0074-core-and-optional-modules.md))** | **Optional** (3D & Presentation / Geometry). Games that do not import `voxel` pay zero compile time, binary size, or sync cost. |
| **Reload & rewind tier ([ARCHITECTURE.md](../ARCHITECTURE.md), [ADR 0043](0043-show-and-data-assets.md))** | **Tier 0** for baked `.mesh` and `.data.vox` assets; **Tier 2 / Tier 3** for small config structs (`GridSpec`, `ExtractOptions`, `StampOp`, `ClearanceProbe`, `ConnectivityMode` derive `core.HotState` and `std.Json`). Large `Volume`, `SurfaceIndex`, and `ClearanceGrid` buffers never live in `GameState`—games keep compact `(seed, spec, version)` in `GameState` and hold the derived `Volume`/`SurfaceIndex`/`ClearanceGrid` in `Show` (or an immutable level handle), rebuilding or reloading whenever `on_reload()` runs or when `on_rewind()` / `tick()` observes a `(seed, spec)` mismatch. |
| **Mutation & revision tracking** | `Volume` carries a monotonically incremented `revision: u64` (bumped on every `stamp` or mutation; `Volume.decode` sets `revision = 1` + stores a `content_crc32: u32`). `SurfaceIndex` and `ClearanceGrid` record `source_revision: u64` and `source_spec: GridSpec`; passing a mismatched pair to `check_connected` fails immediately with `voxel.stale_index`. |
| **Baked-only ship path** | Offline `dev/` tools (`sausage x`) can run `packages/voxel` to emit `.mesh` chunk/collision files and an optional `SGVOXL01` `.data.vox` file, keeping generation recipes entirely outside `app/`. At load time, `app/` loads `.mesh` via `Render.load_mesh`, welds positions into one Jolt `TriangleMesh`, and (if runtime Ring 0 queries are needed) decodes `.data.vox` and builds `SurfaceIndex` directly from the decoded mesh + volume. |

### 2. Coordinate System, Sign Convention, Narrow Band & Brick-Sparse `Volume`

- **Coordinates:** Metres, `+Y` up, right-handed. Sample `(x, y, z)` (`0 <= x < nx`, `0 <= y < ny`, `0 <= z < nz`) lies at `world(x, y, z) = origin + V3(x, y, z) * voxel_size`.
- **Canonical sign convention (enforced everywhere):**
  - **`d < 0.0f32`** = **solid** (matter).
  - **`d >= 0.0f32`** = **open** (air / fluid; `d == 0.0` is open everywhere).
  - Outward gradient `∇d` points **from solid into open space**, matching outward rendered normals and Jolt CCW front faces.
- **Unified narrow-band semantics (`band_m`):**
  - Every sample stored in a `Volume`—whether in a dense brick or a uniform brick—is **clamped to `[-band_m, +band_m]` on write/evaluation**.
  - Default when `GridSpec.band_m == 0.0`: **`band_m = 4.0 * voxel_size`**. Explicit `band_m` must be finite and in `[2.0 * voxel_size, 1024.0]` (`voxel.bad_band`).
  - Because clamping is part of the `Volume`'s exact definition, collapsing a brick whose in-bounds samples all equal `+band_m` (`BRICK_UNIFORM_OPEN`) or `-band_m` (`BRICK_UNIFORM_SOLID`) is **100% bit-exact**—collapsing or expanding a brick changes zero sample values, zero edge crossings, and zero gradients!
- **Brick-sparse `8³` storage (`Volume`):**
  - `BRICK_SIZE = 8u32` (`512` `f32` samples = 2 KiB per dense brick); brick counts `bx = (nx + 7) / 8`, `by = (ny + 7) / 8`, `bz = (nz + 7) / 8`.
  - Flat `brick_table: Vec<u32>` (`0` = uniform open `+band_m`, `1` = uniform solid `-band_m`, `2 + k` = dense brick `k` in `bricks: Vec<f32>`).
  - Partial boundary bricks (when `nx`/`ny`/`nz` is not a multiple of 8) check uniform collapse **only over in-bounds samples** (`x < nx && y < ny && z < nz`) and pad out-of-bounds lanes with the clamped nearest valid sample.
  - **Certified coarse-bound skipping (`build_bounded`):** `BrickHint.Solid` certifies that every sample in the brick's AABB evaluates to `<= -band_m`; `BrickHint.Open` certifies `>= +band_m` (NOT merely `< 0` or `>= 0`!). Anything else returns `BrickHint.Mixed`.
  - **Neighbor-aware brick skip rule (critical for boundary planes!):** Two adjacent uniform bricks of opposite sign (`Open` at sample 7, `Solid` at sample 8) contain a full isosurface plane between them. Therefore, **extraction and DDA raycasting may skip an `8³` brick `B` if and only if `B` is uniform AND all 7 positive-neighbor bricks (`+X, +Y, +Z, +XY, +XZ, +YZ, +XYZ`, clamped to volume bounds) are uniform of the same sign**.
- **Hard safety limits (`VolumeLimits` + world-extent check):**
  - `voxel_size`: finite, in `[0.01, 100.0]` m (`voxel.bad_voxel_size`).
  - **Entire world AABB** (`origin` AND `origin + V3(nx - 1, ny - 1, nz - 1) * voxel_size`): finite and within `[-16_384.0, +16_384.0]` m on every axis (`voxel.bad_origin`), keeping `f32` precision sub-millimetre and matching [nav_bake/level.blood:79](../../packages/nav_bake/src/level.blood#L79).
  - `dims`: each axis in `[2, 1024]`, checked `u64` product `nx * ny * nz <= limits.max_logical_samples` (default `67_108_864`), dense bricks `<= limits.max_active_bricks` (default `32_768` = 64 MiB `f32`) (`voxel.limit`).
  - Any `NaN` or `±Inf` returned by evaluation fails immediately with `voxel.not_finite` naming `(x, y, z)` and world position.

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
    /// Narrow-band clamp in metres (0 defaults to 4.0 * voxel_size; explicit must be >= 2.0 * voxel_size).
    pub band_m: f32 = 0.0f32
}

@derive(Copy, Eq, std.Json, core.HotState)
pub struct VolumeLimits {
    pub max_logical_samples: u64 = 67_108_864u64
    pub max_active_bricks: u32 = 32_768u32
}

@derive(Copy, Eq)
pub enum BrickHint { Solid, Open, Mixed }

pub struct Volume {
    pub spec: GridSpec
    pub revision: u64
    priv brick_table: Vec<u32>
    priv bricks: Vec<f32>
}

/// Evaluate a capturing Blood closure (`core.V3 -> f32`) across all in-bounds samples.
pub fn Volume.build(spec: GridSpec, limits: VolumeLimits, eval: core.V3 -> f32) -> Volume fails { core.Diagnostic }
/// Evaluate with a conservative AABB bound certifying `<= -band_m` (Solid) or `>= +band_m` (Open).
pub fn Volume.build_bounded(spec: GridSpec, limits: VolumeLimits, bound: core.Aabb -> BrickHint, eval: core.V3 -> f32) -> Volume fails { core.Diagnostic }
/// Initialize a uniform volume (`-band_m` if solid, `+band_m` if open) for ordered stamping.
pub fn Volume.filled(spec: GridSpec, limits: VolumeLimits, solid: bool) -> Volume fails { core.Diagnostic }
/// Canonicalizes dense brick ordering to `(bz, by, bx)` scan order without changing sample values.
pub fn Volume.compact(mut v: Volume)
```

### 3. Deterministic SDF Primitives, Smooth Blends, Noise & Ordered Stamping

All math uses `+ - * /`, `floor`, `min`/`max`, and `sqrt`—**zero `sin`/`cos`/`exp`/`log`**—avoiding `libm` variance across OSes (checked via `compat/checks.toml` per [ADR 0054](0054-compatibility-matrix.md)):

- **Exact SDF primitives:** `sd_sphere`, `sd_box`, `sd_round_box`, `sd_capsule`, `sd_tapered_capsule`, `sd_cylinder`, `sd_torus`, `sd_plane`, and `sd_polyline_tube` (ordered hard or smooth union of tapered capsules along a 3D spine). Negative radii or non-finite parameters fail with `voxel.bad_primitive`.
- **CSG & polynomial smooth blends (`k >= 0.0`):** `op_union`, `op_subtract`, `op_intersect`, `op_smooth_union(a, b, k)`, `op_smooth_subtract(a, b, k)`, `op_smooth_intersect(a, b, k)` using quadratic polynomial `smin` (`h = max(k - |a - b|, 0) / k`, bounded support `|a - b| < k`, exact `min` at `k == 0`).
- **Bit-deterministic 3D hash noise:** Integer lattice hash of `(seed, ix, iy, iz)` + quintic fade `t³(t(6t - 15) + 10)` + fixed 12-direction gradient table: `value_noise_3d`, `gradient_noise_3d`, `fbm_3d` (+ exact `fbm_bound(octaves, gain)`), `ridged_3d`, and `domain_warp_3d`.
- **Ordered bounded stamping (`Volume.stamp`):**
  - `StampShape` (`Sphere`, `Box`, `RoundBox`, `Capsule`, `TaperedCapsule`, `Cylinder`, `Torus`, `Plane`, `PolylineTube`) + `BlendMode` (`Union`, `Subtract`, `Intersect`, `SmoothUnion(f32)`, `SmoothSubtract(f32)`, `SmoothIntersect(f32)`) combined in typed `StampOp` (`@derive(std.Json, core.HotState)` for code + JSON/TOML parity).
  - **Smooth radius constraint:** `k` must be finite and **`0.0 <= k <= v.spec.band_m`** (`voxel.bad_blend`), preventing narrow-band swelling when `k > band_m`.
  - **Operation-specific brick support (exact narrow-band & gradient fidelity):**
    - `Union`, `SmoothUnion(k)`, `Subtract`, `SmoothSubtract(k)`: evaluate bricks overlapping `op.bounds()` expanded by `v.spec.band_m + max(k, 2.0 * v.spec.voxel_size)` (for unbounded `Plane`, evaluate all bricks within `band_m + max(k, 2.0 * voxel_size)` of the plane and update distant half-space bricks in O(1) as uniform).
    - `Intersect`, `SmoothIntersect(k)`: every brick outside `op.bounds() + band_m + max(k, 2.0 * voxel_size)` is turned directly into `BRICK_UNIFORM_OPEN` in O(1); overlapping bricks evaluate normally.
  - **Order semantics:** CSG operations and polynomial `smin` are **ordered** (non-commutative, non-associative). Determinism guarantees **bit-identical output for the same ordered recipe** across runs, platforms, and step budgets (`BuildStepper` + `Volume.compact()` canonicalizes dense-brick indices in `(bz, by, bx)` scan order).

```blood
@derive(Copy, Eq, std.Json, core.HotState)
pub enum BlendMode { Union, Subtract, Intersect, SmoothUnion(f32), SmoothSubtract(f32), SmoothIntersect(f32) }

@derive(std.Json, core.HotState)
pub enum StampShape {
    Sphere { center: core.V3 = core.V3 {}, radius: f32 = 1.0f32 }
    Box { center: core.V3 = core.V3 {}, half: core.V3 = core.V3 { x: 1.0f32, y: 1.0f32, z: 1.0f32 } }
    RoundBox { center: core.V3 = core.V3 {}, half: core.V3 = core.V3 { x: 1.0f32, y: 1.0f32, z: 1.0f32 }, radius: f32 = 0.1f32 }
    Capsule { a: core.V3 = core.V3 {}, b: core.V3 = core.V3 { y: 1.0f32 }, radius: f32 = 0.5f32 }
    TaperedCapsule { a: core.V3 = core.V3 {}, b: core.V3 = core.V3 { y: 1.0f32 }, r_a: f32 = 0.5f32, r_b: f32 = 0.5f32 }
    PolylineTube { points: Vec<core.V3> = [], radii: Vec<f32> = [], smooth_k: f32 = 0.0f32 }
}

@derive(std.Json, core.HotState)
pub struct StampOp { pub shape: StampShape = .Sphere {}, pub blend: BlendMode = .Union }

pub fn Volume.stamp(mut v: Volume, op: StampOp, limits: VolumeLimits) fails { core.Diagnostic }
```

### 4. Surface Nets Extraction, Exact Seams, Orientation, Border Caps & Jolt Welding

#### Exact Owner-Cell Bijection & Right-Handed Cyclic Quad Order

Between `nx × ny × nz` samples lie `(nx - 1) × (ny - 1) × (nz - 1)` dual cells. Every interior sign-change grid edge is uniquely identified by `(owner: IV3, axis: Axis)` (one cell can own up to 3 quads—one per axis). Listed in **cyclic right-handed order `[c0, c1, c2, c3]`** so `(c1 - c0) × (c3 - c0)` points along the **positive** axis (`+X`, `+Y`, `+Z`):

| Edge axis | Sample edge | Valid sample range | Owner `(cx, cy, cz)` | Cyclic CCW cells when `open` is at `+axis` (`solid -> open`) |
| --- | --- | --- | --- | --- |
| **X** | `(x,y,z) → (x+1,y,z)` | `x∈[0,nx-2], y∈[1,ny-2], z∈[1,nz-2]` | `(x, y-1, z-1)` | `(cx,cy,cz), (cx,cy+1,cz), (cx,cy+1,cz+1), (cx,cy,cz+1)` |
| **Y** | `(x,y,z) → (x,y+1,z)` | `x∈[1,nx-2], y∈[0,ny-2], z∈[1,nz-2]` | `(x-1, y, z-1)` | `(cx,cy,cz), (cx,cy,cz+1), (cx+1,cy,cz+1), (cx+1,cy,cz)` |
| **Z** | `(x,y,z) → (x,y,z+1)` | `x∈[1,nx-2], y∈[1,ny-2], z∈[0,nz-2]` | `(x-1, y-1, z)` | `(cx,cy,cz), (cx+1,cy,cz), (cx+1,cy+1,cz), (cx,cy+1,cz)` |

When `open` is at the `-axis` endpoint (`open -> solid`), reverse the cyclic order to `[c0, c3, c2, c1]`. Every vertex position is computed from **global cell coordinates** `origin + (V3(cx, cy, cz) + mean) * voxel_size` using fixed edge order `0..12` and guarded crossing parameter `let denom = va - vb; let t = if denom == 0.0f32 { 0.5f32 } else { clamp(va / denom, 0.0f32, 1.0f32) }`.

#### Orientation-Validated Diagonal Split, Coincident Welding & Degenerate Audit

1. **Oriented diagonal split:** Given cyclic quad `[p0, p1, p2, p3]` and outward unit axis vector `e_out`:
   - Split A (`(p0, p1, p2)`, `(p0, p2, p3)`): `min_A = min(dot((p1 - p0) × (p2 - p0), e_out), dot((p2 - p0) × (p3 - p0), e_out))`.
   - Split B (`(p1, p2, p3)`, `(p1, p3, p0)`): `min_B = min(dot((p2 - p1) × (p3 - p1), e_out), dot((p3 - p1) × (p0 - p1), e_out))`.
   - If only one split satisfies `min > 0`, pick it (preventing inverted triangles on twisted quads); if both satisfy `min > 0`, pick the shorter diagonal (`dist_sq(p0, p2) <= dist_sq(p1, p3)`); if neither does, pick `max(min_A, min_B)` and increment `ExtractStats.flipped_quads`.
2. **Position welding BEFORE degenerate dropping:** When a lattice sample equals `0.0f32`, distinct adjacent cells can compute identical vertex positions. Every extracted mesh welds coincident vertices by canonical bit position (`(x + 0.0f32).to_bits()`, matching `geo`'s `place_of` in [mesh.blood:123-134](../../packages/geo/src/mesh.blood#L123-L134)) **before** dropping degenerate/sliver triangles (using `voxel`'s own `is_thin` helper matching `geo`'s `height <= 1e-7 * longest`). This prevents zero-sample aligned carves from leaving unmatched interior edges.
3. **Post-drop incidence & topology audit:** Counts welded directed edges `(u, v)` vs `(v, u)` (matching `geo.bad_shell_edges` in [normals.blood:54-74](../../packages/geo/src/normals.blood#L54-L74)):
   - `interior_open_edges`: unmatched edges with at least one interior vertex (must be `0` for closed volumes without sliver holes).
   - `boundary_open_edges`: unmatched edges lying strictly on the outer sample boundary (legitimate openings such as a skylight).
   - `non_manifold_edges`: welded undirected edges with `up + down > 2` (catching both unbalanced edges and 4-face balanced-winding pinches).
   - `pinch_cells`: active cells whose 8 corner signs have `>= 2` disconnected solid or open face-components.

#### Chunk Halo Stencils, Normals, Border Caps & Single Welded Jolt Collider

- **Exact chunk halos (zero cracks, zero lighting seams):**
  - A chunk owning cells `[x0, x1) × [y0, y1) × [z0, z1)` needs active cell vertices in `[x0, min(x1 + 1, nx - 1))` (1-cell positive halo → samples `[x0 ..= min(nx - 1, x1 + 1)]`).
  - **`NormalMode.FieldGradient` (default):** Evaluates 6-tap central-difference gradients at the cell corners (needing 1 sample before `x0` and 2 samples after the max cell corner `x1`, i.e., samples `[max(0, x0 - 1) ..= min(nx - 1, x1 + 2)]`, dividing by the actual clamped spacing `(hi - lo) * voxel_size` at volume borders) and trilinearly interpolates at the vertex position. Falls back to area-weighted face normal if `|∇d| < 1e-6`.
  - **`NormalMode.SmoothFace` (and gradient fallback):** Accumulates area-weighted face normals across a **1-cell negative AND positive halo** (`[max(0, x0 - 1) .. min(x1 + 1, nx - 1))`) in canonical `(cx, cy, cz, axis)` order so chunk-boundary vertices receive bit-identical normals.
  - **`NormalMode.FlatFace` and `UvMode.BoxProjected`:** Split vertices **strictly inside `to_mesh_builder` (render export)**—never inside `ExtractedMesh`—keeping collision topology 100% shared and unaffected by render splits.
- **Border caps for sunlight & shadow blocking (`BorderCap`):**
  - `BorderCap.None` (default): leaves solid rock exiting the outer volume boundary uncapped (games using `MAT_DOUBLE_SIDED` rely on `mesh_shadow[1]`'s `cull: .None`, [pipelines.blood:196-198](../../packages/render/src/pipelines.blood#L196-L198)).
  - `BorderCap.SolidFaces(mask: u8)` (bitmask for `-X, +X, -Y, +Y, -Z, +Z`): emits outward-facing CCW quads over outer boundary grid faces whose 4 corners are solid (`< 0`), closing buried ceilings/walls so single-sided shadow cascades (`mesh_shadow[0]`) block directional sunlight while open skylight cells (`>= 0`) remain open!
- **Chunked rendering + single welded Jolt collider (`merge_welded`):**
  - `extract_chunks(v, chunk_cells, opts, limits)` produces per-chunk `ChunkMesh` slices for `KeptPart` frustum/shadow culling.
  - `merge_welded(chunks, limits)` welds shared boundary vertices by **exact canonical position bits** (`place_of`)—working identically on freshly extracted chunks AND on baked `.mesh` chunks loaded via `geo.MeshBuilder.from_gsm2`—into **one seamless `ExtractedMesh`**.
  - **Jolt collider guidance:** Hand the single `merge_welded` `(positions, indices)` to `Physics.add_triangle_mesh` so Jolt's `mEnhancedInternalEdgeRemoval` smooths every edge across chunk boundaries (`vendor/src/JoltPhysics/Docs/Architecture.md:699-701`) while using only 1 of `kMaxColliders = 256` slots. Note honestly: Jolt copies vertices/indices ([colliders.h:90](../../packages/jolt/csrc/colliders.h#L90)) and quantizes them into 21-bit local coordinates (`MeshShape.cpp:95`), which can shift or drop ultra-thin triangles at sub-millimetre scale; splitting into multiple Jolt colliders is permitted only when a game explicitly accepts exposed seam edges in exchange for smaller rebuilds.
- **Downstream memory caps (`ExtractLimits`):** Both `extract_mesh` and `extract_chunks` enforce `ExtractLimits { max_vertices = 1_000_000, max_triangles = 2_000_000 }` before growing vectors past the ceiling, preventing pathological inputs (e.g., a `256³` checkerboard with 98M triangles) from OOMing (`voxel.limit`).

```blood
@derive(Copy, Eq, std.Json, core.HotState)
pub enum NormalMode { FieldGradient, SmoothFace, FlatFace }

@derive(Copy, Eq, std.Json, core.HotState)
pub enum UvMode { None, BoxProjected { scale_m: f32 = 1.0f32 } }

@derive(Copy, Eq, std.Json, core.HotState)
pub enum BorderCap { None, SolidFaces(u8) } // bits 0..5 = -X, +X, -Y, +Y, -Z, +Z

@derive(Copy, Eq, std.Json, core.HotState)
pub struct ExtractOptions {
    pub normals: NormalMode = .FieldGradient
    pub border_cap: BorderCap = .None
}

@derive(Copy, Eq, std.Json, core.HotState)
pub struct ExtractLimits {
    pub max_vertices: u32 = 1_000_000u32
    pub max_triangles: u32 = 2_000_000u32
}

pub struct ExtractedMesh {
    pub positions: Vec<core.V3> = []
    pub normals: Vec<core.V3> = []
    pub indices: Vec<u32> = []
    /// Owner cell `(cx, cy, cz)` per emitted triangle (`len == indices.len() / 3`), for O(T) SurfaceIndex building.
    pub tri_owners: Vec<IV3> = []
    pub stats: ExtractStats = ExtractStats {}
}

pub struct ChunkMesh { pub coord: IV3, pub bounds: core.Aabb, pub mesh: ExtractedMesh }

pub fn extract_mesh(v: Volume, opts: ExtractOptions, limits: ExtractLimits) -> ExtractedMesh fails { core.Diagnostic }
pub fn extract_chunks(v: Volume, chunk_cells: u32, opts: ExtractOptions, limits: ExtractLimits) -> Vec<ChunkMesh> fails { core.Diagnostic }
pub fn merge_welded(chunks: [ChunkMesh], limits: ExtractLimits) -> ExtractedMesh fails { core.Diagnostic }
pub fn ExtractedMesh.to_mesh_builder(m: ExtractedMesh, uv: UvMode, normals: NormalMode, group: geo.Group) -> geo.MeshBuilder fails { core.Diagnostic }
pub fn ExtractedMesh.to_gsm2(m: ExtractedMesh, uv: UvMode, normals: NormalMode, group: geo.Group) -> Vec<u8> fails { core.Diagnostic }
pub fn ExtractedMesh.paint_to_mesh_builder(m: ExtractedMesh, uv: UvMode, normals: NormalMode, group: geo.Group, color: (core.V3, core.V3) -> core.Color) -> geo.MeshBuilder fails { core.Diagnostic }
```

### 5. Volumetric Spatial Queries, Exact `SurfaceIndex`, Proven EDT & Swept Connectivity

#### Explicit Boundary & Start-Inside Semantics

- **`OutsideDomain` (`Open` | `Solid`, default `Open` for rays/spans, `Solid` for connectivity):** Explicitly defines the field outside the volume's sample AABB so rays, EDT, and A* never have implicit border behavior.
- **Ray starting inside solid (`d < 0`):** `Volume.raycast` returns `.Some(RayHit { t: 0.0, pos: ray.origin, normal: v.normal(ray.origin), started_inside: true })` (matching [packages/core/src/geometry.blood:1-2](../../packages/core/src/geometry.blood#L1-L2)). `SurfaceIndex.raycast` takes `StartInside { ReturnZero, PassThrough }` (`ReturnZero` default; `PassThrough` matches Jolt's front-face `Cast` semantics).
- **Rays starting outside the volume AABB:** Clip to `[t_enter, min(t_exit, max_t)]`; under `OutsideDomain.Open`, if the entry point on the AABB is solid (`< 0`), return an immediate hit at `t_enter` with the outward AABB face normal; under `OutsideDomain.Solid`, return `t = 0.0, started_inside = true`.

#### 5A. Field Queries on `Volume` (`@budget(max_heap_allocs: 0)`)

- `Volume.contains(p: core.V3) -> bool`, `sample(p) -> f32`, `normal(p) -> core.V3`, `is_solid(p) -> bool` (`sample(p) < 0.0f32`), `nearest_surface(p, max_iters) -> Option<SurfacePoint>`.
- **`Volume.raycast(ray, max_t, outside) -> Option<RayHit>` (exact cubic-isolated DDA):**
  - Traverses cells via 3D Amanatides-Woo DDA, skipping an `8³` brick only when the brick AND its 7 positive neighbors are uniform open (`>= 0`).
  - Inside any cell whose 8 corners straddle 0 (or contain any negative corner), restricts the trilinear field to the cell segment `[0, dt]` as a univariate cubic `P(t) = c3·t³ + c2·t² + c1·t + c0`, solves the quadratic derivative `P'(t) = 3·c3·t² + 2·c2·t + c1 = 0` to partition `[0, dt]` into **at most 3 monotonic sub-intervals**, and runs 12-step bracketed bisection on the **first** sub-interval crossing from `>= 0` into `< 0`! Tangent grazing (`P(t) >= 0` everywhere) does not trigger a hit. Immune to both non-Lipschitz noise and intra-cell double crossings!
- `Volume.is_line_clear(a, b, outside) -> bool`.
- **`Volume.vertical_spans_into(x, z, mut out: Vec<OpenSpan>) -> SpanWriteResult`:**
  - Clears `out` and writes every stacked open interval along column `(x, z)` up to `out.capacity()` with **zero reallocations**, returning `{ written: u32, truncated: bool }`. A column of height `ny` has at most `(ny + 1) / 2` open intervals (callers reserve `ny / 2 + 1` once for guaranteed non-truncation).
  - Each `OpenSpan { floor_y: Option<f32>, floor_normal: core.V3, ceiling_y: Option<f32>, ceiling_normal: core.V3 }` explicitly represents open-bottom (`floor_y = .None`) and open-sky (`ceiling_y = .None`) spans.

#### 5B. Exact Triangle-Backed `SurfaceIndex` (`@budget(max_heap_allocs: 0)` on all queries)

- Built from `(v: Volume, mesh: ExtractedMesh, limits: IndexLimits)` using `mesh.tri_owners` (storing a compact brick-sparse cell-to-triangle slice table: `cell -> (first, count)` over triangles grouped by owner cell, zero duplicate triangle storage!). Stores `source_revision = v.revision` and `source_spec = v.spec`.
- **Exact 8-owner neighborhood rule (zero missed triangles!):** Because a quad owned by `(cx, cy, cz)` has vertices in `[cx..cx+1] × [cy..cy+1] × [cz..cz+1]`, any triangle overlapping dual cell `c = (x, y, z)` is **provably owned by one of the 8 cells `c - {0, 1}³`**!
  - **`SurfaceIndex.raycast(ray, max_t, start_inside) -> Option<RayHit>`:** Walks cells via DDA (skipping only fully neighbor-uniform bricks), tests the triangles of all valid owner cells in `c - {0, 1}³` via Möller–Trumbore (front-face CCW, zero heap allocs), and stops only once `best_t <= cell_exit_t`.
  - **`SurfaceIndex.sphere_clearance(center, max_radius) -> f32`** and **`capsule_clearance(a, b, max_radius) -> f32`:**
    - First checks **containment**: if `center` (or any sampled spine point of `ab`) lies in a **fully solid cell** (all 8 corners `< 0`), returns `0.0`. If it lies in a **fully open cell** (all 8 corners `>= 0`), it is guaranteed on the open side of every Surface Nets triangle (since all triangles lie inside active cells). If it lies in an **active cell**, returns `0.0` whenever `v.sample(p) < 0` OR the nearest triangle within `max_radius` faces away from `p` (angle-weighted pseudonormal / front-face check)—conservatively rejecting ambiguous sub-voxel disagreements between field and mesh!
    - Scans owner cells in `[min_cell - (1, 1, 1) ..= max_cell]` (the `-1` negative margin guarantees every owner cell whose triangles reach the query AABB is checked) and computes exact point-to-triangle / segment-to-triangle distance with zero allocations.

#### 5C. Cell-Seeded `ClearanceGrid` (Proven Bounds) & Swept Connectivity Verification

- **Cell-seeded 3D EDT (`ClearanceGrid.build(v, max_clearance_m, outside, limits) -> ClearanceGrid fails { core.Diagnostic }`):**
  - Classifies each dual cell `c ∈ [0, nx-1) × [0, ny-1) × [0, nz-1)`: **blocked (`seed = 0`)** iff `c` is solid OR active (mixed corner signs); **open (`seed = +∞`)** iff all 8 corners `>= 0`.
  - **Convex-hull proof:** Every Surface Nets quad's 4 vertices lie in a `2×2×1` block of 4 active cells; by convexity, every point of every emitted triangle lies 100% inside the union of active cells.
  - Runs the separable 3D squared Euclidean Distance Transform ([Felzenszwalb & Huttenlocher 2012](https://theoryofcomputing.org/articles/v008a019/)) over bricks within `ceil(max_clearance_m / (8 * voxel_size)) + 1` of any blocked brick (distant open bricks collapse to `Uniform(max_clearance_m)`), honoring `outside: OutsideDomain` (`Solid` treats out-of-bounds boundary neighbors as blocked).
  - For any open cell `c` with EDT distance `D(c)` (metres from `center(c)` to nearest blocked cell center, truncated at `max_clearance_m` with `h = voxel_size`):
    - **Cell-center lower bound:** `dist(center(c), mesh) >= max(0, D(c) - ½√3 · h)` (exact, independent of `|∇d|`).
    - **Cell-center upper bound (when `D(c) < max_clearance_m`):** `dist(center(c), mesh) <= D(c) + ½√3 · h` (for `D(c) >= max_clearance_m`, upper bound is `+∞`, never used to reject!).
    - **Arbitrary point `p` in cell `c`:** widen both margins by an additional `½√3 · h` (`D(c) ± √3 · h`).
- **Full-probe, swept-transition connectivity (`check_connected`):**
  - Uses caller-owned **`mut scratch: SearchScratch`** (reusable open/closed/parent buffers, matching [packages/nav/src/scratch.blood:52-84](../../packages/nav/src/scratch.blood#L52-L84)) and `SearchLimits { max_visited_nodes = 262_144 }`.
  - **Probe shapes (`ClearanceProbe`):** `Sphere { radius }`, `Capsule { radius, height }` (vertical, `height >= 2 * radius`), and `OrientedCapsule { radius, half_axis }` (for horizontal vehicles/creatures).
  - **Full pose validation:** Evaluates **every** sample along the probe's spine segment `AB` (step `<= h / 2`, never just the foot cell!): fast-passes only if every spine sample satisfies `lower_bound >= r`, fast-rejects if any satisfies `upper_bound < r`, and refines borderline poses with exact `SurfaceIndex.capsule_clearance(A, B, r + h)` (falling back to conservative rejection when `surface_opt` is `.None`).
  - **Swept transition validation (zero diagonal corner cutting!):** For every neighbor step `u -> v` of length `L = dist(pos(u), pos(v))` (and the start-to-grid / grid-to-goal connectors!):
    - If both endpoints satisfy `clearance >= r + L / 2`, the entire swept volume is **provably clear** by triangle inequality.
    - Otherwise, recursively checks intermediate pose midpoints (up to depth 2, reducing envelope margin to `L / 8`) against exact `SurfaceIndex` clearance (or rejects without `SurfaceIndex`).
  - **Modes (`ConnectivityMode`):**
    - `Free3D`: 6-connected or 26-connected (with swept transition check preventing corner cuts).
    - `Grounded { max_step_m, max_slope_deg }`: casts `-Y` to floor `(y_floor, n_floor)`, rejects `n_floor.y < cos(max_slope_deg)`, places the capsule's lower sphere center at the **slope-compensated height `foot_y = y_floor + r / n_floor.y + skin`** (`skin = 0.02 m`, preventing false self-collision on flat and sloped ground!), verifies full capsule clearance from `foot_y` to `foot_y + (height - 2r)`, checks `|Δy_floor| <= max_step_m`, verifies intermediate floor support when `L > r`, and checks swept transition clearance.
    - `Hybrid { water_y, max_step_m, max_slope_deg }`: applies `Grounded` where `y >= water_y` and `Free3D` where `y < water_y`, allowing seamless verification of dry-to-submerged passages in one call.
  - **Bidirectional option:** `bidirectional: bool` verifies both `start -> goal` and `goal -> start` (catching one-way drops or ledges in `Grounded`/`Hybrid` mode).
  - Returns `ConnectivityReport { connected, start_clear, goal_clear, visited_cells, path_length_m, min_clearance_m, narrowest_point, blocked_at, path: Vec<core.V3> }`.

```blood
@derive(Copy, Eq, std.Json, core.HotState)
pub enum OutsideDomain { Open, Solid }

@derive(Copy, Eq, std.Json, core.HotState)
pub enum StartInside { ReturnZero, PassThrough }

@derive(Copy, Eq, std.Json)
pub struct RayHit { pub t: f32 = 0.0f32, pub pos: core.V3 = core.V3 {}, pub normal: core.V3 = core.V3 {}, pub cell: IV3 = IV3 {}, pub started_inside: bool = false }

@derive(Copy, Eq, std.Json)
pub struct SurfacePoint { pub pos: core.V3 = core.V3 {}, pub normal: core.V3 = core.V3 {}, pub distance: f32 = 0.0f32 }

@derive(Copy, Eq, std.Json)
pub struct OpenSpan { pub floor_y: Option<f32> = .None, pub floor_normal: core.V3 = core.V3 {}, pub ceiling_y: Option<f32> = .None, pub ceiling_normal: core.V3 = core.V3 {} }

@derive(Copy, Eq, std.Json)
pub struct SpanWriteResult { pub written: u32 = 0u32, pub truncated: bool = false }

@derive(Copy, Eq, std.Json, core.HotState)
pub enum ClearanceProbe {
    Sphere { radius: f32 = 0.35f32 }
    Capsule { radius: f32 = 0.35f32, height: f32 = 1.8f32 }
    OrientedCapsule { radius: f32 = 0.5f32, half_axis: core.V3 = core.V3 { z: 1.0f32 } }
}

@derive(Copy, Eq, std.Json, core.HotState)
pub enum ConnectivityMode {
    Free3D { allow_diagonals: bool = true }
    Grounded { max_step_m: f32 = 0.35f32, max_slope_deg: f32 = 42.0f32 }
    Hybrid { water_y: f32 = 0.0f32, max_step_m: f32 = 0.35f32, max_slope_deg: f32 = 42.0f32 }
}

@derive(Copy, Eq, std.Json, core.HotState)
pub struct SearchLimits { pub max_visited_nodes: u32 = 262_144u32 }
```

### 6. Compact Binary Persistence (`SGVOXL01`, Slice 4)

Persisted volumes (loaded via existing `assets.Kind.Data` as `*.data.vox`, zero cooker changes) use a little-endian, full-header-checksummed format matching Sausage's `SGNAVL01` conventions ([nav/level.blood:104-159](../../packages/nav/src/level.blood#L104-L159)):

| Offset | Field | Meaning |
| --- | --- | --- |
| `0..8` | `magic` | `"SGVOXL01"` |
| `8..12` | `crc32` | `std.hash.crc32` over **all remaining bytes `12..end`** (header metadata AND payload!) |
| `12..16` | `flags` | Bit 0: `1` = `i16` narrow-band quantized, `0` = raw `f32`. Any other bit refused (`voxel.bad_format`). |
| `16..28` | `origin` | `3 × f32` metres |
| `28..32` | `voxel_size` | `f32` metres |
| `32..44` | `dims` | `nx, ny, nz: 3 × u32` |
| `44..48` | `band_m` | `f32` narrow-band half-width (`>= 2.0 * voxel_size`, `<= 1024.0`) |
| `48..52` | `active_bricks` | `u32` count of dense `8³` bricks |
| `52..56` | `payload_bytes` | `u32` byte length of brick table + dense bricks |
| `56..` | `payload` | `bx * by * bz × u32` brick table (`0` open, `1` solid, `2 + k` dense) followed by `active_bricks × 512` samples (`i16` or `f32`) |

**Strict quantization & hostile-input validation:**
- **Sign-preserving `i16` quantization:** Because every sample in `Volume` is already clamped to `[-band_m, +band_m]`, values map to `[-32767, +32767]`, with any strictly negative `v < 0.0f32` clamped to `<= -1i16` so tiny negative solid samples **never** round to `0` and flip solid into open. Error is strictly `<= band_m / 32767` across all stored samples. **`-32768` (`i16::MIN`) is invalid and refused on decode** (`voxel.bad_format`).
- **Mesh/query parity for baked `i16` volumes:** Offline tools writing `i16` `SGVOXL01` alongside `.mesh` should extract the mesh from the quantized/decoded `Volume` (or encode as `f32`) so baked triangles and runtime queries share the exact same scalar field.
- **Checked `u64` decode validation before allocation:** Verifies `bytes.len() >= 56`, `magic`, `crc32`, unknown `flags`, finite `origin`/`voxel_size`/`band_m` + full world AABB in `±16_384 m`, `dims ∈ [2, 1024]`, checked `u64` sample/brick/byte products against `VolumeLimits`, exact `56 + payload_bytes == bytes.len()`, 1-to-1 dense brick references (every index `0..active_bricks` referenced **exactly once**), canonical padding lanes in partial bricks, finite `f32` samples within `[-band_m, +band_m]`, and zero `-32768` `i16` values.

### 7. Built-In Observability

- **Structured stats (`@derive(std.Json)` + `.format()`):** `VolumeStats` (brick counts, active ratio, memory bytes, value range, revision), `ExtractStats` (vertices, triangles, dropped degenerates, `flipped_quads`, `interior_open_edges`, `boundary_open_edges`, `pinch_cells`, `non_manifold_edges`, non-empty chunks, `Aabb`), and `ConnectivityReport`.
- **Debug overlay lines (`Vec<geo.LineSegment>`):** `volume.debug_bounds_lines()` (AABB + active brick wireframes), `volume.debug_slice_lines(axis, index)` (2D cross-section isoline + solid grid), `report.debug_path_lines()` (verified route + narrowest clearance ring). Ring 1 callers convert `geo.LineSegment` to `platform.DebugLine` ([platform/types.blood:332](../../packages/platform/src/types.blood#L332)).
- **2D slice probes:** `volume.slice_ascii(axis, index) -> str` for terminal/unit-test inspection, and `volume.slice_rgba(axis, index, mut out: [u8])` writing signed-distance heatmaps + zero isoline into a caller buffer for visual contact sheets via `packages/observe`.

## Rollout

| Slice | Scope / files | Needs | Acceptance proof | State |
| --- | --- | --- | --- | --- |
| 1. Core volume, SDF/noise & Surface Nets | New `packages/voxel` (`IV3`, `GridSpec`, `Volume`, `8³` sparse bricks with neighbor-aware skip, clamped narrow band, SDF primitives, polynomial smooth blends, hash 3D noise, ordered `StampOp`, Surface Nets `extract_mesh` with cyclic quad order, oriented diagonal split, position welding, `BorderCap`, `ExtractLimits`, `to_mesh_builder`/`to_gsm2`, `VolumeStats`, `ExtractStats`); update `workspace.blood`, `packages/cli/src/rules.blood` (`RING_0: [str; 8]`), `packages/cli/src/guide.blood` (`rings`), `AGENTS.md`, `docs/ARCHITECTURE.md`, `compat/checks.toml` | User accepts ADR 0113 | Unit & property tests: sphere, box, capsule, torus (verifying `dot(face_normal, analytical_sdf_grad) > 0`), low overhang, and stacked-passage volumes extract with `interior_open_edges == 0`; zero-sample-aligned carved spheres (`r = 2, 5`) and capsule (`r = 1`) yield `interior_open_edges == 0`; adjacent uniform-open / uniform-solid bricks extract the full boundary plane across all 6 face directions; twisted-quad orientation case avoids inverted triangles; non-multiple-of-8 dims and uniform empty/solid volumes handled cleanly; `NaN`/`Inf`, `k > band_m`, checkerboard over `ExtractLimits`, and out-of-range world AABB fail with structured `core.Diagnostic`; repeated runs of the same ordered recipe produce bit-identical bytes (pinned checksum in `compat/checks.toml`); `sausage check` and `rules_tests` pass Ring 0 rules (`caps: []`, zero `std.perf`/`std.sync`). | planned |
| 2. Chunked extraction, Jolt welding, shadows & visual/physics proof | `extract_chunks`, `merge_welded`, `UvMode.BoxProjected`, `paint_to_mesh_builder`, `SmoothFace`/`FlatFace` halo normals, debug lines (`debug_bounds_lines`, `debug_slice_lines`), slice probes (`slice_ascii`, `slice_rgba`); `examples/voxel_proof` rendering a seeded stacked-passage cave + rock arch via `KeptPart` chunks with directional sun and running Jolt capsule walks & raycasts against the single welded `TriangleMesh` collider | Slice 1 | Chunked extraction matches monolithic `extract_mesh` triangle-for-triangle with 0 cracks and bit-identical boundary positions and `FieldGradient`/`SmoothFace` normals; `merge_welded` produces 1 welded collider (`interior_open_edges == 0`) well below `kMaxColliders = 256` (both from live chunks and from `GSM2` round-tripped chunks); Jolt sphere/capsule slides across chunk seams without ghost-collision snags; Jolt rays match visible triangles within `< 1 mm`; closed cave ceiling (with `BorderCap.SolidFaces` and/or `MAT_DOUBLE_SIDED`) blocks directional sunlight while skylight admits light; world-space coordinates stay stable across rebuilds; `examples/voxel_proof` renders a labelled multi-view PNG sheet and records cold/warm generation, extraction, and Jolt build times + memory on `128×64×128` and `256×128×256` volumes to set concrete budgets. | planned |
| 3. Spatial queries, `SurfaceIndex`, proven EDT & swept connectivity | `Volume.sample`/`normal`/`is_solid`/`nearest_surface`/`raycast` (cubic-isolated DDA)/`is_line_clear`/`vertical_spans_into`; `SurfaceIndex` (`c - {0,1}³` raycast, `sphere_clearance`, `capsule_clearance`); `ClearanceGrid` (cell-seeded sparse-band 3D EDT); `SearchScratch` + `check_connected` (`Free3D`, `Grounded`, `Hybrid`, bidirectional) and `ConnectivityReport` | Slices 1, 2 | `@budget(max_heap_allocs: 0)` passes on all runtime queries (`sample`, `normal`, `raycast`, `is_line_clear`, `nearest_surface`, `vertical_spans_into` with reserved buffer, `SurfaceIndex.raycast`, `sphere_clearance`, `capsule_clearance`) and repeated `check_connected` with reserved `SearchScratch`; `Volume.raycast` isolates intra-cell cubic double crossings and hits a 1-voxel solid wall even under `4×` gradient distortion; `SurfaceIndex.raycast` and `sphere_clearance`/`capsule_clearance` match brute-force all-triangle checks on 20,000 rays and 2,000 points (0 missed hits, including cell boundaries and active-cell solid disagreement); cell-seeded EDT lower/upper bounds hold against brute-force mesh distance on 10,000 samples (0 violations); `vertical_spans_into` reports stacked passages + open-sky spans; `check_connected` passes bidirectional flat/sloped `Grounded` (up to `max_slope_deg`), `Free3D`, and `Hybrid` dry-to-submerged routes, rejects diagonal corner-cutting walls, low overhangs, and unsupported gaps (reporting `blocked_at` within 1 voxel), and works with `OrientedCapsule`; `SurfaceIndex.raycast` agrees with Jolt `Cast` on 1,000 rays on Slice 2's cave and arch (verifying occlusion through solid rock and marker anchoring to surface normals); stale `revision` fails with `voxel.stale_index`. | planned |
| 4. Binary codec (`SGVOXL01`) & steppable cursors | `Volume.encode`/`decode` (`f32` and sign-preserving `i16`, full-header+payload CRC32, hostile-input suite); plain-`u32` brick-stepped `BuildStepper` (taking `eval` closure per `step`) and `ExtractStepper` (compatible with `jobs.WorkBudget`, zero dependency on `packages/jobs`); `sausage guide voxel` + `bun tools/sync_guides.ts` | Slices 2, 3 | Round-trip tests verify `f32` bit-identity and `i16` max error `<= band_m / 32767` with 0 solid-to-open sign flips on tiny negative samples; hostile fixtures (bad magic, bad CRC, flipped header metadata with recomputed CRC, unknown flags, over-limit dims/overflows, duplicate/missing dense brick refs, `-32768` sample, truncated/trailing bytes, `NaN`) all return structured `core.Diagnostic` without panic; stepped build/extract produces bit-identical `Volume` (after `compact`) and `ExtractedMesh` to one-shot calls across step budgets `1`, `7`, `64`, `u32::MAX`. | planned |
| 5. Later (deferred until measured trigger) | Multi-resolution LOD / streaming residency, runtime incremental re-meshing/excavation, multi-component saddle vertex-splitting, or Dual Contouring sharp-feature extractor | Measured bottleneck on a real game | New ADR or amendment backed by measured memory, load-time, or frame-time data. | deferred |

## Alternatives considered

- **Marching Cubes / Transvoxel:** Larger 256-entry (plus 512 transition) lookup tables, more triangles at the same grid spacing, and transition-mesh complexity unnecessary for bounded static caves and arches.
- **Dual Contouring (QEF + Hermite data):** Preserves razor-sharp edges, but requires per-edge Hermite normal storage, complex QEF solvers that can push vertices out of cells, and manifold stitching—high cost for organic rock/reef surfaces.
- **Extend `packages/geo` directly:** `packages/geo` focuses on explicit boundary-representation meshes and 2D parametric layout ([ADR 0038](0038-procedural-geometry-and-parametric-layout.md)); adding 3D volumetric grids, noise, EDT clearance, and 3D A* connectivity would bloat `geo` for games that only need prisms, paths, and sweeps.
- **Rely on Jolt physics queries alone (no Ring 0 spatial queries):** Pulls Ring 2 FFI (`packages/jolt`) into pure Ring 0 generation, seed validation, and unit tests, breaking Three-Ring isolation and blocking headless seed-repair loops inside `sim/`.
- **Wrap a C++ library (OpenVDB / FastNoise2):** Violates Ring 0 (`caps: []`, zero FFI), adds cross-platform static-library build/licensing overhead (`tools/build_deps.ts`), and blocks deterministic Ring 0 simulation use.
- **One Jolt `TriangleMesh` collider per render chunk:** Exhausts Jolt's `kMaxColliders = 256` ([jolt_shim.cpp:55](../../packages/jolt/csrc/jolt_shim.cpp#L55)) on medium-sized caves and breaks `mEnhancedInternalEdgeRemoval` at every chunk seam.

## Limits & risks

- **Pre-mortem — slow pure-Blood evaluation on large caves:** *A `256 × 128 × 256` cave with multi-octave FBM takes multiple seconds in Blood, slowing seed iteration.* **Mitigation:** Brick-sparse `build_bounded` skips bricks certified beyond `±band_m`, Slice 2 benchmarks real release timings on `128×64×128` and `256×128×256` volumes before higher resolutions are chosen, and Slice 4 adds `BuildStepper` + offline `SGVOXL01` caching.
- **Pre-mortem — noisy distortion seals a passage or fools clearance:** *Adding rock relief narrows a low overhang below capsule height, or non-unit gradients fool naive SDF checks.* **Mitigation:** `Volume.raycast` uses cubic-isolated DDA, `ClearanceGrid` uses a cell-seeded EDT with proven bounds independent of `|∇d|`, and `check_connected` verifies full capsule poses and swept transitions against exact `SurfaceIndex` triangles, reporting `blocked_at` so generators can reject or locally widen the route.
- **Pre-mortem — lighting leaks, chunk seams, or physics snags:** *Sunlight leaks through an uncapped cave ceiling, chunk borders show normal seams, or capsules catch on chunk seams.* **Mitigation:** `BorderCap.SolidFaces` (or `MAT_DOUBLE_SIDED`) seals shadows, exact `[-1, +2]` gradient and `[-1, +1]` face halos make chunk normals bit-identical, and `merge_welded` feeds one welded `TriangleMesh` to Jolt so `mEnhancedInternalEdgeRemoval` smooths every seam.
- **Rounded sharp features & saddle pinches:** Naive Surface Nets rounds sharp 90° edges (features smaller than ~`1.5 × voxel_size` round or vanish) and emits 1 vertex per active cell, so diagonal saddles create pinched non-manifold vertices (counted in `ExtractStats.pinch_cells` / `non_manifold_edges`). Games needing crisp architectural edges should compose `packages/geo` or scene props alongside the voxel volume.
- **Discretized connectivity paths:** `check_connected` searches voxel cell centers (with swept transition envelopes), so a tight passage whose only valid centerline weaves strictly between cell centers by `< 0.5 × voxel_size` can be conservatively rejected (false negative). Choosing `voxel_size <= 0.5 * agent_radius` keeps this margin small.
- **Jolt 21-bit quantization & single-collider trade-off:** Jolt quantizes `TriangleMesh` vertices internally (`MeshShape.cpp:95`), so extreme volume extents or sub-millimetre sliver triangles can differ slightly from Ring 0 `SurfaceIndex`; keeping volumes within bounded cave/arch sizes (`<= 512 m`) keeps quantization well below `0.3 mm`.
- **No runtime excavation or streaming LOD in v1:** Re-meshing and rebuilding a 100K-triangle Jolt collider takes tens of milliseconds (~55 ms measured in ADR 0040); runtime digging or infinite streaming requires a follow-up ADR backed by measured triggers.
- **Cross-platform FMA determinism:** Polynomial/hash math avoids `sin`/`cos`/`exp`, but CPU fused multiply-add contraction differences between x86-64 AVX2 and ARM64 are unverified in Blood 0.0.25 until checked by the Slice 1 checksum in `compat/checks.toml`.

## As built
