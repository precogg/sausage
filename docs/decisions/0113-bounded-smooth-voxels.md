# ADR 0113: Bounded Smooth Voxel Volumes, Surface Nets Extraction, and Volumetric Spatial Queries (`packages/voxel`)

- **Date:** 2026-12-28
- **Status:** Accepted
- **Accepted:** 2026-12-28, by the user, with the recommendation of every open question
- **Builds on:** [ADR 0001](0001-three-ring-workspace-and-dependencies.md), [ADR 0032](0032-core-math-geometry-and-rng.md), [ADR 0038](0038-procedural-geometry-and-parametric-layout.md), [ADR 0040](0040-physics-shapes-kinematic-motion-and-colliders.md), [ADR 0043](0043-show-and-data-assets.md), [ADR 0047](0047-kept-meshes-and-poses-on-the-gpu.md), [ADR 0054](0054-compatibility-matrix.md), [ADR 0074](0074-core-and-optional-modules.md), [ADR 0092](0092-how-we-write-adrs.md), [ADR 0096](0096-navmesh-from-3d-scenes.md), [ADR 0100](0100-jobs-and-effort-budgeting.md)

## Open questions (answered on 2026-12-28, all as recommended)

1. **Brick-sparse (`8³` bricks with uniform collapse) vs. flat dense `Vec<f32>` for `Volume` storage?** A flat dense array is simpler to index, but a `256 × 128 × 256` volume (`64 m × 32 m × 64 m` at `0.25 m`) uses 32 MiB of `f32` samples and forces extraction and raycasting to scan every interior rock and open-air cell. Brick-sparse (`8³`) adds a brick table and neighbor-halo reads, targeting roughly 4–8× lower memory and extraction work on surface-dominated caves and arches (hypothesis to be measured in Slice 2) while mapping directly to `SGVOXL01` serialization. *(Recommended: brick-sparse `8³` with uniform collapse over clamped narrow-band values and optional certified coarse-bound skipping during evaluation.)*
2. **Should `packages/voxel` depend on `packages/geo` (Ring 0, Optional) or only `packages/core`?** Depending on `packages/geo` reuses `geo.MeshBuilder`, `to_gsm2()`, `project_box()`, `MeshStats`, and `geo.LineSegment` while staying strictly Ring 0 (`caps: []`, zero FFI). Depending only on `packages/core` avoids pulling `geo` into physics-only tools at the cost of duplicating `GSM2`/`GSM3` encoding or adding a glue package. *(Recommended: depend on `packages/core` and `packages/geo`.)*
3. **Should the compact binary codec (`SGVOXL01`, loaded via existing `.data.*` / `assets.Kind.Data`) land in Slice 4, or earlier?** Offline-baked caves/arches need `.mesh` (already supported by `sausage cook`) plus `SGVOXL01` so the shipping `app/` can run Ring 0 spatial queries without linking generation recipes; small seeded levels can also generate at load time. *(Recommended: settle the `SGVOXL01` wire format in this ADR and build it in Slice 4 once Slices 1–3 prove extraction, query correctness, and real timings on test chambers and arches.)*
4. **Provide both field-backed queries (`Volume.raycast`, `Volume.sample`) AND exact triangle-backed queries (`SurfaceIndex` built from `ExtractedMesh` or baked `geo.MeshBuilder`s)?** Field-only queries need no mesh memory, but on distorted SDFs the trilinear isosurface can differ from the Surface Nets mesh by over `0.4` voxels in extreme corners. `SurfaceIndex` indexes triangles into overlapping grid cells so raycasts, clearance checks, and connectivity refinement match the visible and Jolt triangles exactly (estimated ~3–8 MiB for a 100K-triangle cave). *(Recommended: provide both, with `SurfaceIndex` optional for `Free3D` and required for `Grounded` / `Hybrid` connectivity.)*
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
8. **Blood language & reload semantics ([geo/uv.blood](../../packages/geo/src/uv.blood), [geo/shape.blood](../../packages/geo/src/shape.blood), [core/hot_state.blood](../../packages/core/src/hot_state.blood), [nav/level.blood](../../packages/nav/src/level.blood), [cli/glue.blood](../../packages/cli/src/glue.blood)):**
   - Capturing closures in Blood 0.0.25 use **`A -> B`** and **`(A, B) -> C`** (as in [uv.blood:14](../../packages/geo/src/uv.blood#L14) and [shape.blood:96](../../packages/geo/src/shape.blood#L96)); `fn(A) -> B` accepts only non-capturing function pointers. Closures are second-class and cannot be stored in structs. `std.Vec` reports reserved capacity via `.cap()`.
   - `@derive(core.HotState)` forbids fixed-size arrays and requires every field type to implement `HotState` ([hot_state.blood:491-518](../../packages/core/src/hot_state.blood#L491-L518)); `geo.Group` currently derives only `Copy, Eq, std.Json` ([mesh.blood:7](../../packages/geo/src/mesh.blood#L7)).
   - Under `sausage dev`, DVR rewind restores `GameState` without rerunning `on_reload` unless the show is recreated; games synchronize `Show` caches in `on_rewind` ([ADR 0043](0043-show-and-data-assets.md), [glue.blood:237-244](../../packages/cli/src/glue.blood#L237-L244)).
   - Ring 0 binary codecs (`SGNAVL01`) use 8-byte ASCII magic + `std.hash.crc32` ([nav/level.blood:104-159](../../packages/nav/src/level.blood#L104-L159)).

### What other engines do, what breaks, and what Sausage adopts or rejects

| Engine / Library | Approach | What developers actually use, avoid, and complain about | Sausage's stance |
| --- | --- | --- | --- |
| **Naive Surface Nets** ([Gibson 1998](https://www.merl.com/publications/TR98-24), [0fps.net](https://0fps.net/2012/07/12/smooth-voxel-terrain-part-2/), [fast-surface-nets-rs](https://github.com/bonsairobo/fast-surface-nets-rs)) | Dual method: 1 vertex per active cell at mean edge zero-crossing; quads across sign-change edges; padded chunk halo + gradient normals | **Used for** smooth organic caves/terrain: fewer triangles than Marching Cubes, no 256-case lookup tables, clean chunk stitching. **Complaints:** rounds sharp corners; naive Laplacian smoothing shrinks passages and cracks seams; diagonal saddles create pinched non-manifold vertices (fixed in VTK via vertex splitting, [vtkSurfaceNets3D](https://vtk.org/doc/nightly/html/classvtkSurfaceNets3D.html)); multi-resolution LOD stitching is painful. | **Adopt** Surface Nets with canonical cyclic quad ordering, orientation-validated diagonal splitting, position welding before degenerate drop, virtual-layer border capping, and gradient normals. **Reject** naive Laplacian smoothing and v1 LOD stitching; report pinch/non-manifold counts. |
| **Marching Cubes & Transvoxel** ([Transvoxel](https://transvoxel.org/), [godot_voxel](https://github.com/Zylann/godot_voxel)) | Primal edge vertices + transition cells for LOD seams; 8/16-bit SDF channels | **Used for** infinite LOD terrain in Godot (`VoxelLodTerrain`). **Complaints:** 8-bit SDFs cause terracing/normal banding; reverse-SDF sign bugs and non-unit gradients break edits/queries; Transvoxel tables are opaque with async LOD normal/crack artifacts; C++ module builds hurt CI; synchronous concave physics bakes stall play. | **Adopt** `f32` in-memory + sign-preserving `i16` narrow-band persistence (never `i8`), explicit sign convention (`< 0` solid), and pure-Blood zero-FFI packaging. **Reject** Transvoxel/LOD until a measured bottleneck demands it. |
| **Dual Contouring** ([Ju et al. 2002](https://www.cs.rice.edu/~jwarren/papers/dualcontour.pdf)) | Dual QEF solver over Hermite edge intersections + normals | **Used for** sharp cliffs/CSG mixed with smooth terrain. **Complaints:** high complexity, numerical QEF instability (vertices escaping cells), heavy Hermite memory overhead, and complex manifold stitching. | **Reject for v1.** Organic rock/reef surfaces do not require Hermite creases; architecture stays extensible for a future QEF extractor. |
| **Unreal Voxel Plugin** ([voxelplugin.com](https://voxelplugin.com/)) | Chunked smooth SDF + node graph + async collision cooking + multi-material splatting | **Used for** destructible caves and large terrains. **Complaints:** runtime digging causes CPU/collision hitches; multi-material sections multiply draw calls; triplanar shader cost; netcode replication of arbitrary edits is hard. | **Adopt** single-material world-space triplanar + unified render/collision extraction. **Reject** runtime excavation, visual node graphs, and multi-material chunk splitting in v1. |
| **OpenVDB / NanoVDB** ([openvdb.org](https://www.openvdb.org/)) | Hierarchical sparse B+ trees (`8³`–`32³` leaf bricks) for narrow-band level sets | **Used for** sparse memory layout when 80–90% of a volume is uniform. **Complaints:** C++ dependency, VFX focus; NanoVDB locks GPU topology read-only. | **Adopt** flat 1-level sparse `8³` narrow-band bricks in pure Blood. **Reject** C++ VDB dependencies. |
| **Inigo Quilez SDFs, EDT & Angle-Weighted Pseudonormals** ([distfunctions](https://iquilezles.org/articles/distfunctions/), [smin](https://iquilezles.org/articles/smin/), [Felzenszwalb & Huttenlocher 2012](https://theoryofcomputing.org/articles/v008a019/), [Baerentzen & Aanaes 2005](https://doi.org/10.1109/TVCG.2005.49)) | Exact analytical SDF primitives + polynomial smooth blends (`smin`); separable `O(N)` Euclidean Distance Transform; signed distance via feature pseudonormals | **Used universally** for procedural caves, arches, and exact mesh distance/containment. **Pitfall:** adding noise/warps breaks `|∇d| = 1`, so naive sphere-tracing overshoots thin walls and raw `d(p) >= r` misreports clearance. | **Adopt** exact primitives + polynomial `smin` (zero trig/exp, bounded support) + cubic-isolated DDA raycasting + cell-seeded conservative EDT + AABB-indexed `SurfaceIndex` with angle-weighted pseudonormals and exact swept-capsule checks. |

**Where evidence is thin:** Blood 0.0.25 release-build throughput of pure-Blood 3D hash FBM evaluation, Surface Nets extraction, and 3D EDT on `128×64×128` and `256×128×256` volumes has not been measured yet (memory savings and generation budgets are hypotheses/targets until Slice 2 measures them). Cross-platform bit-identity of `f32` math across Linux x86-64, Windows x86-64, and macOS arm64 (FMA contraction) is untested until checked in `compat/checks.toml`.

## Decision

### 1. Package Boundary, Rings, Module Tier, Reload & Invalidation

| Property | Choice |
| --- | --- |
| **Package** | `packages/voxel` (new) |
| **Ring** | **Ring 0** (`caps: []`, zero `needs`, zero FFI, zero `std.perf`, zero `std.sync`, zero `effort`). Depends only on `packages/core` and `packages/geo`. Added to `cli.RING_0` (`[str; 8]` in [rules.blood:7](../../packages/cli/src/rules.blood#L7)), `AGENTS.md` Hard Invariant #2, and `rings` in [guide.blood:21](../../packages/cli/src/guide.blood#L21). |
| **Module tier ([ADR 0074](0074-core-and-optional-modules.md))** | **Optional** (3D & Presentation / Geometry). Games that do not import `voxel` pay zero compile time, binary size, or sync cost. |
| **Reload & rewind tier ([ARCHITECTURE.md](../ARCHITECTURE.md), [ADR 0043](0043-show-and-data-assets.md))** | **Tier 0** for baked `.mesh` and `.data.vox` assets; **Tier 2 / Tier 3** for small config structs (`GridSpec`, `ExtractOptions`, `StampOp`, `ClearanceProbe`, `ConnectivityMode` derive `core.HotState` and `std.Json`). Large `Volume`, `SurfaceIndex`, and `ClearanceGrid` buffers never live in `GameState`—games keep compact `(seed, spec, generator_version)` in `GameState` and hold derived `Volume`/`SurfaceIndex`/`ClearanceGrid` in `Show`, rebuilding or reloading in `on_reload()`, `on_rewind()`, or `tick()` whenever `(seed, spec, generator_version)` differs from the cached key. |
| **Content identity & stale-index guard** | `Volume` keeps `spec`, `revision: u64`, and `content_hash: u64` **private** with read-only accessors (`v.spec()`, `v.revision()`, `v.content_hash()`). `content_hash` is a canonical 64-bit FNV-1a digest over `(spec, canonical brick table, brick samples)` computed on `build`/`decode` and refreshed lazily or on `stamp`/`compact` (alongside a monotonic `revision` bump). `ExtractedMesh`, `SurfaceIndex`, and `ClearanceGrid` record `source_hash: u64` and `source_spec: GridSpec`; passing mismatched sources (including two different decoded volumes with identical `GridSpec`) fails immediately with `voxel.stale_index`. |
| **Baked-only ship path** | Offline `dev/` tools (`sausage x`) run `packages/voxel` to emit `.mesh` chunk files and an optional `SGVOXL01` `.data.vox` file, keeping generation recipes outside `app/`. At load time, `app/` loads `.mesh` via `Render.load_mesh`, welds positions into one Jolt `TriangleMesh` via `merge_welded_builders`, and (if runtime Ring 0 queries are needed) decodes `.data.vox` and builds `SurfaceIndex` directly from the decoded `.mesh` builders via `SurfaceIndex.from_mesh_builders` (no `tri_owners` sidecar required!). |

### 2. Coordinate System, Sign Convention, Narrow Band & Brick-Sparse `Volume`

- **Coordinates:** Metres, `+Y` up, right-handed. Sample `(x, y, z)` (`0 <= x < nx`, `0 <= y < ny`, `0 <= z < nz`) lies at `world(x, y, z) = origin + V3(x, y, z) * voxel_size`.
- **Canonical sign convention (enforced everywhere):**
  - **`d < 0.0f32`** = **solid** (matter).
  - **`d >= 0.0f32`** = **open** (air / fluid; `d == 0.0` is open everywhere).
  - Outward gradient `∇d` points **from solid into open space**, matching outward rendered normals and Jolt CCW front faces.
- **Unified narrow-band semantics (`band_m`):**
  - Every sample stored in a `Volume`—whether in a dense brick or a uniform brick—is **clamped to `[-band_m, +band_m]` when written**.
  - Default when `GridSpec.band_m == 0.0`: **`band_m = 4.0 * voxel_size`**. Explicit `band_m` must be finite and in `[2.0 * voxel_size, 1024.0]` (`voxel.bad_band`).
  - Because clamping is part of the `Volume`'s exact stored state, collapsing a brick whose in-bounds samples all equal `+band_m` (`BRICK_UNIFORM_OPEN`) or `-band_m` (`BRICK_UNIFORM_SOLID`) is **100% bit-exact**—collapsing or expanding a brick changes zero sample values, zero edge crossings, and zero gradients.
- **Brick-sparse `8³` storage (`Volume`):**
  - `BRICK_SIZE = 8u32` (`512` `f32` samples = 2 KiB per dense brick); brick counts `bx = (nx + 7) / 8`, `by = (ny + 7) / 8`, `bz = (nz + 7) / 8`.
  - Flat `brick_table: Vec<u32>` (`0` = uniform open `+band_m`, `1` = uniform solid `-band_m`, `2 + k` = dense brick `k` in `bricks: Vec<f32>`).
  - Partial boundary bricks (when `nx`/`ny`/`nz` is not a multiple of 8) check uniform collapse **only over in-bounds samples** (`x < nx && y < ny && z < nz`) and pad out-of-bounds lanes with the clamped nearest valid sample.
  - **Certified coarse-bound skipping (`build_bounded`):** `BrickHint.Solid` certifies every sample in the brick's AABB evaluates to `<= -band_m`; `BrickHint.Open` certifies `>= +band_m` (NOT merely `< 0` or `>= 0`). Anything else returns `BrickHint.Mixed`.
  - **Neighbor-aware brick skip rule:** Two adjacent uniform bricks of opposite sign (`Open` at sample 7, `Solid` at sample 8) contain a full isosurface plane between them. **Extraction and DDA raycasting may skip an `8³` brick `B` if and only if `B` is uniform AND all 7 positive-neighbor bricks (`+X, +Y, +Z, +XY, +XZ, +YZ, +XYZ`, treating any masked `BorderCap` exterior face as uniform Open!) are uniform of the same sign**.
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
    /// Narrow-band clamp in metres (0 defaults to 4.0 * voxel_size; explicit must be in [2.0 * voxel_size, 1024.0]).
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
    priv spec: GridSpec
    priv revision: u64
    priv content_hash: u64
    priv brick_table: Vec<u32>
    priv bricks: Vec<f32>
}

pub fn Volume.spec(v: Volume) -> GridSpec
pub fn Volume.revision(v: Volume) -> u64
pub fn Volume.content_hash(v: Volume) -> u64
pub fn Volume.build(spec: GridSpec, limits: VolumeLimits, eval: core.V3 -> f32) -> Volume fails { core.Diagnostic }
pub fn Volume.build_bounded(spec: GridSpec, limits: VolumeLimits, bound: core.Aabb -> BrickHint, eval: core.V3 -> f32) -> Volume fails { core.Diagnostic }
pub fn Volume.filled(spec: GridSpec, limits: VolumeLimits, solid: bool) -> Volume fails { core.Diagnostic }
pub fn Volume.compact(mut v: Volume)
```

### 3. Deterministic SDF Primitives, Smooth Blends, Noise & Ordered Stamping

All math uses `+ - * /`, `floor`, `min`/`max`, and `sqrt`—**zero `sin`/`cos`/`exp`/`log`**—avoiding `libm` variance across OSes (checked via `compat/checks.toml` per [ADR 0054](0054-compatibility-matrix.md)):

- **Exact SDF primitives:** `sd_sphere`, `sd_box`, `sd_round_box`, `sd_capsule`, `sd_tapered_capsule`, `sd_cylinder`, `sd_torus`, `sd_plane`, and `sd_polyline_tube` (ordered hard or smooth union of tapered capsules along a 3D spine). Negative radii, zero-length cylinder/plane normals, or non-finite parameters fail with `voxel.bad_primitive`.
- **CSG & polynomial smooth blends (`k >= 0.0`):** `op_union`, `op_subtract`, `op_intersect`, `op_smooth_union(a, b, k)`, `op_smooth_subtract(a, b, k)`, `op_smooth_intersect(a, b, k)` using quadratic polynomial `smin` (`h = max(k - |a - b|, 0) / k`, bounded support `|a - b| < k`, exact `min` at `k == 0`).
- **Bit-deterministic 3D hash noise:** Integer lattice hash of `(seed, ix, iy, iz)` + quintic fade `t³(t(6t - 15) + 10)` + fixed 12-direction gradient table: `value_noise_3d`, `gradient_noise_3d`, `fbm_3d` (+ exact `fbm_bound(octaves, gain)`), `ridged_3d`, and `domain_warp_3d`.
- **Ordered bounded stamping (`Volume.stamp`):**
  - **Operand clamping rule (exact skipped-vs-evaluated equivalence):** Each stamped sample computes **`clamp(blend(stored_sample, raw_shape_dist, k), -band_m, +band_m)`**—never pre-clamping `raw_shape_dist` before `blend`! (Note: because `stored_sample` is already clamped at `±band_m` from prior stamps, sequential stamping into a narrow-band volume can differ slightly far from the surface compared to an unclamped analytical expression tree, while `k <= band_m` guarantees zero sign flips and exact brick-skip equivalence.)
  - **Smooth radius & polyline validation:** `k` must be finite and **`0.0 <= k <= band_m`** (`voxel.bad_blend`). For `PolylineTube`, `smooth_k` must satisfy `0.0 <= smooth_k <= band_m`, and `op.bounds()` expands the spine's capsule AABB by **`smooth_k`** (upper-bounding multi-segment smooth-union swelling) before adding the stamp margin.
  - **Operation-specific brick support:**
    - `Union`, `SmoothUnion(k)`, `Subtract`, `SmoothSubtract(k)`: evaluate bricks overlapping `op.bounds()` expanded by `band_m + max(k, 2.0 * voxel_size)` (for unbounded `Plane`, evaluate bricks within `band_m + max(k, 2.0 * voxel_size)` of the plane and update distant solid-side half-space bricks in O(1) as uniform).
    - `Intersect`, `SmoothIntersect(k)`: every brick outside `op.bounds() + band_m + max(k, 2.0 * voxel_size)` (or on the open side of a `Plane` beyond that margin) becomes `BRICK_UNIFORM_OPEN` in O(1); overlapping bricks evaluate normally.
  - **Order semantics:** CSG operations and polynomial `smin` are **ordered** (non-commutative, non-associative). Determinism guarantees **bit-identical output for the same ordered recipe** across runs, platforms, and step budgets (`Volume.compact()` canonicalizes dense-brick numbering to `(bz, by, bx)` scan order).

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
    Cylinder { a: core.V3 = core.V3 {}, b: core.V3 = core.V3 { y: 1.0f32 }, radius: f32 = 0.5f32 }
    Torus { center: core.V3 = core.V3 {}, axis: core.V3 = core.V3 { y: 1.0f32 }, major_r: f32 = 1.0f32, minor_r: f32 = 0.25f32 }
    Plane { plane: core.Plane = core.Plane {} }
    PolylineTube { points: Vec<core.V3> = [], radii: Vec<f32> = [], smooth_k: f32 = 0.0f32 }
}

@derive(std.Json, core.HotState)
pub struct StampOp { pub shape: StampShape = .Sphere {}, pub blend: BlendMode = .Union }

pub fn Volume.stamp(mut v: Volume, op: StampOp, limits: VolumeLimits) fails { core.Diagnostic }
```

### 4. Surface Nets Extraction, Exact Seams, Virtual-Layer Border Caps & Jolt Welding

#### Exact Owner-Cell Bijection & Right-Handed Cyclic Quad Order

Between `nx × ny × nz` samples lie `(nx - 1) × (ny - 1) × (nz - 1)` dual cells (extended by 1 virtual cell layer on any face enabled in `BorderCap.SolidFaces`, see below). Every interior sign-change grid edge is uniquely identified by `(owner: IV3, axis: Axis)`. Listed in **cyclic right-handed order `[c0, c1, c2, c3]`** so `(c1 - c0) × (c3 - c0)` points along the **positive** axis (`+X`, `+Y`, `+Z`):

| Edge axis | Sample edge | Valid interior sample range | Owner `(cx, cy, cz)` | Cyclic CCW cells when `open` is at `+axis` (`solid -> open`) |
| --- | --- | --- | --- | --- |
| **X** | `(x,y,z) → (x+1,y,z)` | `x∈[0,nx-2], y∈[1,ny-2], z∈[1,nz-2]` | `(x, y-1, z-1)` | `(cx,cy,cz), (cx,cy+1,cz), (cx,cy+1,cz+1), (cx,cy,cz+1)` |
| **Y** | `(x,y,z) → (x,y+1,z)` | `x∈[1,nx-2], y∈[0,ny-2], z∈[1,nz-2]` | `(x-1, y, z-1)` | `(cx,cy,cz), (cx,cy,cz+1), (cx+1,cy,cz+1), (cx+1,cy,cz)` |
| **Z** | `(x,y,z) → (x,y,z+1)` | `x∈[1,nx-2], y∈[1,ny-2], z∈[0,nz-2]` | `(x-1, y-1, z)` | `(cx,cy,cz), (cx+1,cy,cz), (cx+1,cy+1,cz), (cx,cy+1,cz)` |

When `open` is at the `-axis` endpoint (`open -> solid`), reverse the cyclic order to `[c0, c3, c2, c1]`. Every vertex position is computed from **global cell coordinates** `origin + (V3(cx, cy, cz) + mean) * voxel_size` using fixed edge order `0..12` and guarded crossing parameter `let denom = va - vb; let t = if denom == 0.0f32 { 0.5f32 } else { clamp(va / denom, 0.0f32, 1.0f32) }`.

#### Virtual-Layer Border Caps (`BorderCap`) & Open-Edge Classification

- **`BorderCap.None` (default):** Extracts strictly over `[0, nx-1) × [0, ny-1) × [0, nz-1)`. Uncapped cave materials blocking directional sun shadows set `MAT_DOUBLE_SIDED` (`mesh_shadow[1]` with `cull: .None`, [pipelines.blood:196-198](../../packages/render/src/pipelines.blood#L196-L198)).
- **`BorderCap.SolidFaces(mask: u8)`** (bits `0..5` = `-X, +X, -Y, +Y, -Z, +Z`): Conceptually pads each masked outer face with **one virtual open sample layer (`+band_m`)** outside the volume, extending the extracted dual-cell range by 1 cell on that face while **clamping emitted virtual-cell vertex coordinates onto the volume's sample AABB**.
  - Because Surface Nets itself extracts the masked boundary, the cap **stitches seamlessly** to mixed-sign crossings with zero 0.5-voxel gap and zero open edges (`interior_open_edges == 0`).
  - Because the virtual layer is uniform Open (`+band_m`), any uniform Solid brick touching a masked face sees an opposite-sign neighbor and is **automatically exempt from uniform-brick skipping**.
  - Because every emitted triangle is indexed by its world-space AABB in `SurfaceIndex` (§5B), cap triangles participate identically in raycasts, clearance, and shadows.
- **Orientation-validated diagonal split:** Given cyclic quad `[p0, p1, p2, p3]` and outward unit axis vector `e_out`:
  - Split A (`(p0, p1, p2)`, `(p0, p2, p3)`): `min_A = min(dot((p1 - p0) × (p2 - p0), e_out), dot((p2 - p0) × (p3 - p0), e_out))`.
  - Split B (`(p1, p2, p3)`, `(p1, p3, p0)`): `min_B = min(dot((p2 - p1) × (p3 - p1), e_out), dot((p3 - p1) × (p0 - p1), e_out))`.
  - If only one split satisfies `min > 0`, pick it; if both satisfy `min > 0`, pick the shorter diagonal (`dist_sq(p0, p2) <= dist_sq(p1, p3)`); if neither does, pick `max(min_A, min_B)` and increment `ExtractStats.flipped_quads` **only when no quad edge collapsed to zero length** (avoiding false positives on zero-sample degenerate edges).
- **Position welding BEFORE degenerate dropping:** Weld coincident vertices by canonical bit position (`(x + 0.0f32).to_bits()`, matching `geo`'s `place_of`, [mesh.blood:123-134](../../packages/geo/src/mesh.blood#L123-L134)) **before** dropping degenerate/sliver triangles (using `voxel`'s own `is_thin` helper matching `height <= 1e-7 * longest`).
- **Post-drop incidence & topology audit:** Counts welded directed edges `(u, v)` vs `(v, u)` (matching [normals.blood:54-74](../../packages/geo/src/normals.blood#L54-L74)):
  - **`boundary_open_edges`:** Unmatched edges whose two endpoints both originate from cells lying in the **same outermost dual-cell layer** (`cx == c_min.x`, `cx == c_max.x`, `cy == c_min.y`, `cy == c_max.y`, `cz == c_min.z`, or `cz == c_max.z`) on an uncapped face (legitimate openings such as a sinkhole skylight).
  - **`chunk_seam_edges`:** In per-chunk `ExtractStats`, unmatched edges lying on a shared inter-chunk boundary plane (excluded from `interior_open_edges`).
  - **`interior_open_edges`:** All remaining unmatched edges (`0` for valid closed or skylight-open caves).
  - **`non_manifold_edges`:** Welded undirected edges with `up + down > 2` (catching both unbalanced edges and 4-face balanced-winding pinches).
  - **`pinch_cells`:** Active cells whose 8 corner signs have `>= 2` disconnected solid or open face-components.

#### Chunk Halo Stencils, Normals & Single Welded Jolt Collider

- **Exact chunk halos (zero cracks, zero lighting seams):**
  - A chunk owning cells `[x0, x1) × [y0, y1) × [z0, z1)` reads active cell vertices in `[x0, min(x1 + 1, c_end.x))` (1-cell positive halo → samples `[x0 ..= min(nx - 1, x1 + 1)]`).
  - **`NormalMode.FieldGradient` (default):** Evaluates 6-tap central-difference gradients over samples `[max(0, x0 - 1) ..= min(nx - 1, x1 + 2)]` (dividing by actual clamped spacing `(hi - lo) * voxel_size` at volume borders) and trilinearly interpolates at the vertex position. Falls back to area-weighted face normal if `|∇d| < 1e-6`.
  - **`NormalMode.SmoothFace` (and gradient fallback):** Accumulates area-weighted face normals across a **1-cell negative AND positive halo** (`[max(c_start.x, x0 - 1) .. min(c_end.x, x1 + 1))`) in canonical `(cx, cy, cz, axis)` order so chunk-boundary vertices receive bit-identical normals.
  - **Render-only splits (`flat: bool`, `UvMode.BoxProjected`):** `ExtractedMesh` stores smooth welded normals from extraction (`FieldGradient` or `SmoothFace`). `to_mesh_builder(uv, flat, group)` splits vertices only at render export when `flat == true` or `UvMode.BoxProjected` is requested—leaving collision topology 100% shared and unaffected.
- **Chunked rendering + single welded Jolt collider (`merge_welded` / `merge_welded_builders`):**
  - `extract_chunks(v, chunk_cells, opts, limits)` produces per-chunk `ChunkMesh` slices for `KeptPart` frustum/shadow culling.
  - `merge_welded(chunks, limits)` and `merge_welded_builders(builders, limits)` weld shared boundary vertices by **exact canonical position bits** (`place_of`) into **one seamless `ExtractedMesh`**, feeding 1 Jolt `TriangleMesh` (`kMaxColliders = 256`) so Jolt's `mEnhancedInternalEdgeRemoval` smooths every seam (`vendor/src/JoltPhysics/Docs/Architecture.md:699-701`). Note: Jolt copies vertices/indices ([colliders.h:90](../../packages/jolt/csrc/colliders.h#L90)) and quantizes them into 21-bit local coordinates (`MeshShape.cpp:95`); splitting into multiple colliders trades seam smoothing for smaller rebuilds.
- **Downstream memory caps (`ExtractLimits`):** `extract_mesh`, `extract_chunks`, and `merge_welded*` enforce `ExtractLimits { max_vertices = 1_000_000, max_triangles = 2_000_000 }` before growing vectors past the ceiling (`voxel.limit`).

```blood
@derive(Copy, Eq, std.Json, core.HotState)
pub enum NormalMode { FieldGradient, SmoothFace }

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
    pub source_hash: u64 = 0u64
    pub source_spec: GridSpec = GridSpec {}
    pub stats: ExtractStats = ExtractStats {}
}

pub struct ChunkMesh { pub coord: IV3, pub bounds: core.Aabb, pub mesh: ExtractedMesh }

pub fn extract_mesh(v: Volume, opts: ExtractOptions, limits: ExtractLimits) -> ExtractedMesh fails { core.Diagnostic }
pub fn extract_chunks(v: Volume, chunk_cells: u32, opts: ExtractOptions, limits: ExtractLimits) -> Vec<ChunkMesh> fails { core.Diagnostic }
pub fn merge_welded(chunks: [ChunkMesh], limits: ExtractLimits) -> ExtractedMesh fails { core.Diagnostic }
pub fn merge_welded_builders(builders: [geo.MeshBuilder], limits: ExtractLimits) -> ExtractedMesh fails { core.Diagnostic }
pub fn ExtractedMesh.to_mesh_builder(m: ExtractedMesh, uv: UvMode, flat: bool, group: geo.Group) -> geo.MeshBuilder fails { core.Diagnostic }
pub fn ExtractedMesh.to_gsm2(m: ExtractedMesh, uv: UvMode, flat: bool, group: geo.Group) -> Vec<u8> fails { core.Diagnostic }
pub fn ExtractedMesh.paint_to_mesh_builder(m: ExtractedMesh, uv: UvMode, flat: bool, group: geo.Group, color: (core.V3, core.V3) -> core.Color) -> geo.MeshBuilder fails { core.Diagnostic }
```

### 5. Volumetric Spatial Queries, Exact `SurfaceIndex`, Proven EDT & Swept Connectivity

#### Explicit Boundary & Start-Inside Semantics

- **`OutsideDomain` (`Open` | `Solid`, default `Open` for rays/spans, `Solid` for connectivity):** Explicitly defines the space outside the volume's sample AABB `[origin, origin + (dims - 1) * voxel_size]`.
- **Ray starting inside solid (`d < 0`):** `Volume.raycast` returns `.Some(RayHit { t: 0.0, pos: ray.origin, normal: v.normal(ray.origin), started_inside: true })` (matching [packages/core/src/geometry.blood:1-2](../../packages/core/src/geometry.blood#L1-L2)). `SurfaceIndex.raycast` takes `StartInside { ReturnZero, PassThrough }` (`ReturnZero` default; `PassThrough` matches Jolt's front-face `Cast` semantics).
- **Rays crossing the volume AABB:** Clip to `[t_enter, min(t_exit, max_t)]`. If the ray starts outside under `OutsideDomain.Solid`, return `t = 0.0, started_inside = true`; under `OutsideDomain.Open`, if the entry point on the AABB is solid (`< 0`), hit at `t_enter` with the outward AABB face normal. If a ray starts inside an open volume and exits the AABB without hitting interior solid under `OutsideDomain.Solid`, return `.Some(RayHit { t: t_exit, pos: ray.at(t_exit), normal: inward_aabb_face_normal, ... })`.

#### 5A. Field Queries on `Volume` (`@budget(max_heap_allocs: 0)`)

- `Volume.contains(p: core.V3) -> bool`, `sample(p) -> f32`, `normal(p) -> core.V3`, `is_solid(p) -> bool` (`sample(p) < 0.0f32`), `nearest_surface(p, max_iters) -> Option<SurfacePoint>`.
- **`Volume.raycast(ray, max_t, outside) -> Option<RayHit>` (exact cubic-isolated DDA):**
  - Traverses cells via 3D Amanatides-Woo DDA, skipping an `8³` brick only when the brick AND its 7 positive neighbors are uniform open (`>= 0`).
  - **Cell-face rounding guard:** On entering any cell `k` after the start cell (when the ray did not start inside), if `P(0) < 0` (or `P(0) == 0` with `P'(0) < 0`), return an immediate hit at `t = t_cell_enter`—preventing rays from leaking through sample-aligned floors or walls due to floating-point entry rounding!
  - Otherwise, inside any cell containing a negative corner, restricts the trilinear field to the cell segment `[0, dt]` as a univariate cubic `P(t) = c3·t³ + c2·t² + c1·t + c0`, solves the quadratic derivative `P'(t) = 0` to partition `[0, dt]` into **at most 3 monotonic sub-intervals**, and runs 12-step bracketed bisection on the **first** sub-interval crossing from `>= 0` into `< 0`. Tangent grazing (`P(t) >= 0` everywhere) does not trigger a hit.
- `Volume.is_line_clear(a, b, outside) -> bool`.
- **`Volume.vertical_spans_into(x, z, mut out: Vec<OpenSpan>) -> SpanWriteResult`:**
  - Clears `out` and writes every stacked open interval along `(x, z)` up to `out.cap()` with **zero reallocations**, returning `{ written: u32, truncated: bool }`. A column of height `ny` has at most `(ny + 1) / 2` spans (reserving `ny / 2 + 1` once guarantees non-truncation).
  - `OpenSpan { floor_y: Option<f32>, floor_normal: core.V3, ceiling_y: Option<f32>, ceiling_normal: core.V3 }` explicitly represents open-bottom (`.None`) and open-sky (`.None`) spans.

#### 5B. Unified AABB-Cell `SurfaceIndex` (`@budget(max_heap_allocs: 0)` on all queries)

- **Unified construction & ownership:** `SurfaceIndex` owns a welded copy of `(positions, indices)` together with precomputed **angle-weighted feature pseudonormals** (face, welded-edge, and welded-vertex pseudonormals per [Baerentzen & Aanaes 2005](https://doi.org/10.1109/TVCG.2005.49), plus non-manifold/open-edge flags) and a compact brick-sparse CSR cell-to-triangle-reference table (`cell_offsets: Vec<u32>`, `tri_refs: Vec<u32>`).
  - Each triangle `t` is inserted into **every dual cell overlapped by its AABB** (expanded by `1e-5 * voxel_size` for exact face ties), bounded by `IndexLimits { max_tri_refs = 8_000_000 }` (`voxel.limit`).
  - Works **identically** from `ExtractedMesh` (`SurfaceIndex.build(v, mesh, limits)`), from `BorderCap` meshes, AND from baked `.mesh` files (`SurfaceIndex.from_mesh_builders(v, builders, limits)`)—zero `tri_owners` metadata needed!
  - Stores `source_hash = v.content_hash()` and `source_spec = v.spec()` (checked against `v` on every query or connectivity call).
- **`SurfaceIndex.raycast(idx, v, ray, max_t, outside, start_inside) -> Option<RayHit>`:**
  - Walks cells via DDA (skipping uniform-open neighbor bricks, and checking `OutsideDomain.Solid` exit), tests triangles listed directly in cell `c` via Möller–Trumbore (front-face CCW, zero heap allocs; duplicate hits across cells resolve harmlessly by smallest `t`), and stops once `best_t <= cell_exit_t`.
- **Radius-independent active-cell containment + `OutsideDomain.Solid` clearance:**
  - **`SurfaceIndex.is_point_open(idx, v, p, outside) -> bool`:**
    1. Outside volume AABB → `outside == .Open`.
    2. Fully solid cell (all 8 corners `< 0`) → `false`; fully open cell (all 8 corners `>= 0`) → `true`.
    3. Active cell `c`: if `v.sample(p) < 0` → `false`. Otherwise, find the **true nearest mesh feature** to `p` **independently of any query `max_radius`**: check triangles in `c` first to obtain `d_best`, then expand cell search to `ceil(min(d_best, √3·h) / h)` (at most `±2` cells around `c`, guaranteed to contain the global nearest surface feature because `c` is active!). Evaluate `dot(p - q, n_pseudo)`: return `true` only if `> 0` and the nearest feature is not a non-manifold/ambiguous seam edge (if no triangle exists within `±2` cells, fall back to `v.sample(p) >= 0`).
  - **`SurfaceIndex.sphere_clearance(idx, v, center, max_radius, outside) -> f32`** and **`capsule_clearance(idx, v, a, b, max_radius, outside) -> f32`:**
    1. If `!is_point_open` at `center` (or any sampled spine point of `ab`), return `0.0`.
    2. Start `best = max_radius`; if `outside == .Solid`, clamp `best = min(best, dist_to_volume_aabb_faces(query))` (returning `0.0` if outside the AABB).
    3. Test exact point-to-triangle / segment-to-triangle distance over all triangles referenced in cells overlapping the query's AABB (`±best`). Zero heap allocations.
  - **`SurfaceIndex.sphere_cast_down(idx, v, origin, radius, max_dist, outside) -> Option<SphereContact>`** and **`swept_capsule_clear(idx, v, a0, b0, a1, b1, radius, outside) -> bool`:**
    - `sphere_cast_down`: exact analytical downward sphere-vs-triangle sweep over cells in the column's AABB `[origin.xz ± r, origin.y - max_dist - r .. origin.y + r]`, returning `{ y_center, point, normal, is_edge_or_vertex }` for exact resting height on flats, ramps, steps, and ridges!
    - `swept_capsule_clear`: checks endpoint containment, `OutsideDomain.Solid` AABB face clearance, and exact minimum distance from the swept spine parallelogram (two triangles `(a0, b0, b1)` and `(a0, b1, a1)`) to every triangle referenced in cells overlapping the swept AABB (`±radius`). Zero heap allocations.

#### 5C. Cell-Seeded `ClearanceGrid` (Conservative Lower Bound) & Exact Swept Connectivity

- **Cell-seeded 3D EDT (`ClearanceGrid.build(v, max_clearance_m, outside, limits) -> ClearanceGrid fails { core.Diagnostic }`):**
  - Classifies each dual cell `c`: **blocked (`seed = 0`)** iff `c` is solid OR active; **open (`seed = +∞`)** iff all 8 corners `>= 0`.
  - **Convex-hull proof:** Every Surface Nets quad's 4 vertices lie in a `2×2×1` block of active cells, so every emitted triangle lies 100% inside the union of active cells (and any `BorderCap` virtual-layer triangle lies on the outer blocked face).
  - Runs the separable 3D squared Euclidean Distance Transform ([Felzenszwalb & Huttenlocher 2012](https://theoryofcomputing.org/articles/v008a019/)) over bricks within `ceil(max_clearance_m / (8 * h)) + 1` of any blocked brick (honoring `outside: OutsideDomain` and `ClearanceLimits { max_active_cells = 16_777_216 }`), yielding a **proven conservative lower bound**:
    - Cell center: `dist(center(c), mesh ∪ solid_outside) >= max(0, D(c) - ½√3 · h)`.
    - Arbitrary point `p` in cell `c`: `>= max(0, D(c) - √3 · h)`.
  - `ClearanceGrid` intentionally provides **only this proven lower bound** (fast-pass in O(1); never claims a finite upper bound to fast-reject, avoiding false rejections when boundary active cells emit zero triangles).
- **Full-probe, exact-swept connectivity (`check_connected`):**
  - Uses caller-owned reusable **`mut scratch: SearchScratch`** (which owns open/closed/parent arrays AND `scratch.path: Vec<core.V3>`, making repeated searches zero-alloc once reserved!) and `SearchLimits { max_visited_nodes = 262_144 }`.
  - Validates `v.content_hash() == clearance.source_hash` and (when provided) `v.content_hash() == surface.source_hash` (`voxel.stale_index`).
  - **Probe shapes (`ClearanceProbe`):** `Sphere { radius }`, `Capsule { radius, height }` (`height >= 2 * radius`), and `OrientedCapsule { radius, half_axis }`.
  - **Modes (`ConnectivityMode`):**
    - **`Free3D { allow_diagonals }`:** Works with `Option<SurfaceIndex>` (fast-passes spine cells where EDT `lower_bound >= r` and transitions where both endpoints have `>= r + L / 2`; borderline poses/transitions refine with `SurfaceIndex.capsule_clearance` / `swept_capsule_clear`, or conservatively reject when `surface` is `.None`).
    - **`Grounded { max_step_m, max_slope_deg }` (requires `SurfaceIndex`; fails with `voxel.needs_surface` if `.None`):**
      1. Finds exact resting foot height via `SurfaceIndex.sphere_cast_down` from the candidate cell's upper open point → `y_contact`, contact normal `n_contact` (triangle face normal; for edge/vertex contact, contact push-out normal). Rejects if `n_contact.y < cos(max_slope_deg)`.
      2. Sets lower sphere center `foot_y = y_contact + skin` (`skin = 0.01 m` strictly for numerical separation from the contact face) and verifies full capsule clearance (`[foot_y, foot_y + (height - 2r)]`, radius `r`).
      3. For each neighbor step `u -> v` (and start/goal connectors): requires `|foot_v - foot_u| <= max_step_m`, verifies a supporting floor within `max_step_m` below the horizontal midpoint if `L > r`, and runs **exact `swept_capsule_clear`** along the 3-segment step trajectory: **up** to `y_hi = max(foot_u, foot_v)`, **across** to `(v.x, y_hi, v.z)`, **down** to `foot_v`!
    - **`Hybrid { water_y, max_step_m, max_slope_deg }` (requires `SurfaceIndex`):**
      - `water_y` is a world `+Y` plane. Defines an explicit **overlap band** where a column may host both a **Grounded node** (when resting `foot_y >= water_y - (height - r)`) and a **Swim (`Free3D`) node** (when capsule center `center_y <= water_y`).
      - **Mode-switch edges:** `Grounded -> Swim` (entering water, including stepping off a vertical bank deeper than `max_step_m`) connects whenever `swept_capsule_clear` passes; `Swim -> Grounded` (exiting onto a beach or ledge) connects whenever `swept_capsule_clear` passes AND the exit rise `foot_y - swim_foot_y <= max_step_m` (or `y_contact <= water_y + max_step_m`).
  - **Bidirectional option (`bidirectional: bool`):** Verifies both `start -> goal` and `goal -> start`.
  - Returns `ConnectivityReport { connected, start_clear, goal_clear, visited_cells, path_len: u32, path_length_m, min_clearance_m, narrowest_point, blocked_at }` (with waypoints written into `scratch.path[0..path_len]`).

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
pub struct SphereContact { pub y_center: f32 = 0.0f32, pub point: core.V3 = core.V3 {}, pub normal: core.V3 = core.V3 {}, pub on_edge_or_vertex: bool = false }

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
pub struct IndexLimits { pub max_tri_refs: u32 = 8_000_000u32 }

@derive(Copy, Eq, std.Json, core.HotState)
pub struct ClearanceLimits { pub max_active_cells: u64 = 16_777_216u64 }

@derive(Copy, Eq, std.Json, core.HotState)
pub struct SearchLimits { pub max_visited_nodes: u32 = 262_144u32 }

pub fn SurfaceIndex.build(v: Volume, mesh: ExtractedMesh, limits: IndexLimits) -> SurfaceIndex fails { core.Diagnostic }
pub fn SurfaceIndex.from_mesh_builders(v: Volume, builders: [geo.MeshBuilder], limits: IndexLimits) -> SurfaceIndex fails { core.Diagnostic }
pub fn SurfaceIndex.raycast(idx: SurfaceIndex, v: Volume, ray: core.Ray, max_t: f32, outside: OutsideDomain, start_inside: StartInside) -> Option<RayHit>
pub fn SurfaceIndex.is_point_open(idx: SurfaceIndex, v: Volume, p: core.V3, outside: OutsideDomain) -> bool
pub fn SurfaceIndex.sphere_clearance(idx: SurfaceIndex, v: Volume, center: core.V3, max_radius: f32, outside: OutsideDomain) -> f32
pub fn SurfaceIndex.capsule_clearance(idx: SurfaceIndex, v: Volume, a: core.V3, b: core.V3, max_radius: f32, outside: OutsideDomain) -> f32
pub fn SurfaceIndex.sphere_cast_down(idx: SurfaceIndex, v: Volume, origin: core.V3, radius: f32, max_dist: f32, outside: OutsideDomain) -> Option<SphereContact>
pub fn SurfaceIndex.swept_capsule_clear(idx: SurfaceIndex, v: Volume, a0: core.V3, b0: core.V3, a1: core.V3, b1: core.V3, radius: f32, outside: OutsideDomain) -> bool
pub fn ClearanceGrid.build(v: Volume, max_clearance_m: f32, outside: OutsideDomain, limits: ClearanceLimits) -> ClearanceGrid fails { core.Diagnostic }
pub fn check_connected(v: Volume, clearance: ClearanceGrid, surface: Option<SurfaceIndex>, start: core.V3, goal: core.V3, probe: ClearanceProbe, mode: ConnectivityMode, outside: OutsideDomain, bidirectional: bool, limits: SearchLimits, mut scratch: SearchScratch) -> ConnectivityReport fails { core.Diagnostic }
```

### 6. Compact Binary Persistence (`SGVOXL01`, Slice 4)

Persisted volumes (loaded via existing `assets.Kind.Data` as `*.data.vox`, zero cooker changes) use a little-endian, full-header-checksummed format matching Sausage's `SGNAVL01` conventions ([nav/level.blood:104-159](../../packages/nav/src/level.blood#L104-L159)):

| Offset | Field | Meaning |
| --- | --- | --- |
| `0..8` | `magic` | `"SGVOXL01"` |
| `8..12` | `crc32` | `std.hash.crc32` over **all remaining bytes `12..end`** (header metadata AND payload) |
| `12..16` | `flags` | Bit 0: `1` = `i16` narrow-band quantized, `0` = raw `f32`. Any other bit refused (`voxel.bad_format`). |
| `16..28` | `origin` | `3 × f32` metres |
| `28..32` | `voxel_size` | `f32` metres (`[0.01, 100.0]`) |
| `32..44` | `dims` | `nx, ny, nz: 3 × u32` (`[2, 1024]` each) |
| `44..48` | `band_m` | `f32` narrow-band half-width (`[2.0 * voxel_size, 1024.0]`) |
| `48..52` | `active_bricks` | `u32` count of dense `8³` bricks |
| `52..56` | `payload_bytes` | `u32` exact byte length of brick table + dense bricks |
| `56..` | `payload` | `bx * by * bz × u32` brick table (`0` open, `1` solid, `2 + k` dense) followed by `active_bricks × 512` samples (`i16` or `f32`) |

**Strict quantization & hostile-input validation:**
- **Sign- and non-zero-preserving `i16` quantization:** Because every sample in `Volume` is clamped to `[-band_m, +band_m]`, values map to `[-32767, +32767]` via deterministic round-half-away-from-zero (`q = trunc(v * 32767 / band_m + sign(v) * 0.5)`), clamping any strictly negative `v < 0.0f32` to `<= -1i16` AND any strictly positive `v > 0.0f32` to `>= +1i16` (so `0i16` represents exact `0.0f32` only—preventing both solid-to-open flips AND tiny open cavities collapsing to zero!). Error is strictly `<= band_m / 32767` across all stored samples. **`-32768` (`i16::MIN`) is invalid and refused on decode** (`voxel.bad_format`).
- **Mesh/query parity for baked `i16` volumes:** Offline tools writing `i16` `SGVOXL01` alongside `.mesh` should extract the mesh from the quantized/decoded `Volume` (or encode as `f32`) so baked triangles and runtime queries share the exact same scalar field.
- **Checked `u64` decode validation before allocation:** Verifies `bytes.len() >= 56`, `magic`, `crc32`, unknown `flags`, full construction-time ranges (`voxel_size ∈ [0.01, 100.0]`, `band_m ∈ [2.0 * voxel_size, 1024.0]`, `dims ∈ [2, 1024]`, full world AABB in `±16_384 m`), checked `u64` limits against `VolumeLimits`, **explicit `payload_bytes == 4 * bx * by * bz + active_bricks * 512 * sample_stride`** AND `56 + payload_bytes == bytes.len()`, 1-to-1 dense brick references (every `0..active_bricks` referenced **exactly once**), canonical padding lanes in partial bricks, finite `f32` samples within `[-band_m, +band_m]`, and zero `-32768` `i16` values.

### 7. Built-In Observability

- **Structured stats (`@derive(std.Json)` + `.format()`):** `VolumeStats` (brick counts, active ratio, memory bytes, value range, revision, content hash), `ExtractStats` (vertices, triangles, dropped degenerates, `flipped_quads`, `interior_open_edges`, `boundary_open_edges`, `chunk_seam_edges`, `pinch_cells`, `non_manifold_edges`, non-empty chunks, `Aabb`), and `ConnectivityReport`.
- **Debug overlay lines (`Vec<geo.LineSegment>`):** `volume.debug_bounds_lines()` (AABB + active brick wireframes), `volume.debug_slice_lines(axis, index)` (2D cross-section isoline + solid grid), `scratch.debug_path_lines(report)` (verified route + narrowest clearance ring). Ring 1 callers convert `geo.LineSegment` to `platform.DebugLine` ([platform/types.blood:332](../../packages/platform/src/types.blood#L332)).
- **2D slice probes:** `volume.slice_ascii(axis, index) -> str` for terminal/unit-test inspection, and `volume.slice_rgba(axis, index, mut out: [u8])` writing signed-distance heatmaps + zero isoline into a caller buffer for visual contact sheets via `packages/observe`.

## Rollout

| Slice | Scope / files | Needs | Acceptance proof | State |
| --- | --- | --- | --- | --- |
| 1. Core volume, SDF/noise & Surface Nets | New `packages/voxel` (`IV3`, `GridSpec`, `Volume` with private fields + `content_hash`, `8³` sparse bricks with 7-neighbor skip, clamped narrow band, SDF primitives, polynomial smooth blends, hash 3D noise, ordered `StampOp` including `Cylinder`/`Torus`/`Plane`, Surface Nets `extract_mesh` with cyclic quad order, oriented diagonal split, position welding, virtual-layer `BorderCap`, `ExtractLimits`, `to_mesh_builder`/`to_gsm2`, `VolumeStats`, `ExtractStats`); update `workspace.blood`, `packages/cli/src/rules.blood` (`RING_0: [str; 8]`), `packages/cli/src/guide.blood` (`rings`), `AGENTS.md`, `docs/ARCHITECTURE.md`, `compat/checks.toml` | User accepts ADR 0113 | Unit & property tests: sphere, box, capsule, torus (verifying `dot(face_normal, analytical_sdf_grad) > 0`), low overhang, and stacked-passage volumes extract with `interior_open_edges == 0`; zero-sample-aligned carved spheres (`r = 2, 5`) and capsule (`r = 1`) yield `interior_open_edges == 0`; uncapped skylight cave reports `interior_open_edges == 0` and `boundary_open_edges > 0`; `BorderCap.SolidFaces` stitches seamlessly with `interior_open_edges == 0`; adjacent uniform-open / uniform-solid bricks extract the full boundary plane across all 6 face directions; twisted-quad orientation case avoids inverted triangles; smooth-stamp skipped-vs-evaluated equivalence holds; non-multiple-of-8 dims and uniform empty/solid volumes handled cleanly; `NaN`/`Inf`, `k > band_m`, checkerboard over `ExtractLimits`, and out-of-range world AABB fail with structured `core.Diagnostic`; repeated runs of the same ordered recipe produce bit-identical bytes (pinned checksum in `compat/checks.toml`); `sausage check` and `rules_tests` pass Ring 0 rules (`caps: []`, zero `std.perf`/`std.sync`). | planned |
| 2. Chunked extraction, Jolt welding, shadows & visual/physics proof | `extract_chunks`, `merge_welded`, `merge_welded_builders`, `UvMode.BoxProjected`, `paint_to_mesh_builder`, `SmoothFace` halo normals, `flat: bool` export split, debug lines (`debug_bounds_lines`, `debug_slice_lines`), slice probes (`slice_ascii`, `slice_rgba`); `examples/voxel_proof` rendering a seeded stacked-passage cave + rock arch via `KeptPart` chunks with directional sun and running Jolt capsule walks & raycasts against the single welded `TriangleMesh` collider | Slice 1 | Chunked extraction matches monolithic `extract_mesh` triangle-for-triangle with 0 cracks and bit-identical boundary positions and `FieldGradient`/`SmoothFace` normals; `merge_welded` and `merge_welded_builders` produce 1 welded collider (`interior_open_edges == 0`) well below `kMaxColliders = 256`; Jolt sphere/capsule slides across chunk seams without ghost-collision snags; Jolt rays match visible triangles within `< 1 mm`; closed cave ceiling (with `BorderCap.SolidFaces` and with `MAT_DOUBLE_SIDED`) blocks directional sunlight while skylight admits light; world-space coordinates stay stable across rebuilds; `examples/voxel_proof` renders a labelled multi-view PNG sheet and records cold/warm generation, extraction, and Jolt build times + memory on `128×64×128` and `256×128×256` volumes to set concrete budgets. | planned |
| 3. Spatial queries, `SurfaceIndex`, proven EDT & exact swept connectivity | `Volume.sample`/`normal`/`is_solid`/`nearest_surface`/`raycast` (cubic-isolated DDA + face-entry guard + `OutsideDomain.Solid` exit)/`is_line_clear`/`vertical_spans_into`; AABB-cell `SurfaceIndex` (`build`, `from_mesh_builders`, angle-weighted pseudonormals, radius-independent `is_point_open`, `raycast`, `sphere_clearance`, `capsule_clearance`, `sphere_cast_down`, `swept_capsule_clear`); `ClearanceGrid` (cell-seeded lower-bound 3D EDT); `SearchScratch` + `check_connected` (`Free3D`, `Grounded`, `Hybrid`, bidirectional) and `ConnectivityReport` | Slices 1, 2 | `@budget(max_heap_allocs: 0)` passes on all runtime queries (`sample`, `normal`, `raycast`, `is_line_clear`, `nearest_surface`, `vertical_spans_into` with reserved buffer, `SurfaceIndex` queries) and repeated `check_connected` with reserved `SearchScratch`; `Volume.raycast` isolates intra-cell cubic double crossings, never drops sample-aligned floors/walls across varied origins, and hits a 1-voxel solid wall under `4×` gradient distortion; `SurfaceIndex` (both live and baked via `from_mesh_builders`, and with `BorderCap`) matches brute-force all-triangle raycasts (20,000 rays, 0 missed) and clearance (2,000 points, including isolated-`+1` rock-buried points with `max_radius = 0.1` and `OutsideDomain.Solid` boundaries); cell-seeded EDT lower bound has 0 violations on 10,000 samples; `vertical_spans_into` reports stacked passages + open-sky spans; `check_connected` passes default-spacing (`0.25 m`) flat floors, 42° ramps, 0.30 m steps, convex ridges, 10° shallow beaches, and vertical drop-off banks (`Hybrid`, bidirectional), rejects diagonal corner-cutting walls, low overhangs, and unsupported gaps (reporting `blocked_at` within 1 voxel), works with `OrientedCapsule`, fails with `voxel.needs_surface` when `Grounded`/`Hybrid` gets `.None`, and fails with `voxel.stale_index` on content-hash mismatch (including two decoded volumes with identical `GridSpec`); `SurfaceIndex.raycast` agrees with Jolt `Cast` on 1,000 rays on Slice 2's cave and arch (occlusion + normal-aligned markers). | planned |
| 4. Binary codec (`SGVOXL01`) & steppable cursors | `Volume.encode`/`decode` (`f32` and sign/non-zero-preserving `i16`, full-header+payload CRC32, hostile-input suite); plain-`u32` brick-stepped `BuildStepper` (taking `eval` closure per `step`) and `ExtractStepper` (compatible with `jobs.WorkBudget`, zero dependency on `packages/jobs`); `sausage guide voxel` + `bun tools/sync_guides.ts` | Slices 2, 3 | Round-trip tests verify `f32` bit-identity and `i16` max error `<= band_m / 32767` with 0 solid-to-open flips AND 0 tiny-open cavity collapses; hostile fixtures (bad magic, bad CRC, flipped header metadata with recomputed CRC, mismatched `payload_bytes` with valid CRC, unknown flags, over-limit dims/overflows, duplicate/missing dense brick refs, `-32768` sample, truncated/trailing bytes, `NaN`) all return structured `core.Diagnostic` without panic; stepped build/extract produces bit-identical `Volume` (after `compact`) and `ExtractedMesh` to one-shot calls across step budgets `1`, `7`, `64`, `u32::MAX`. | planned |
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
- **Pre-mortem — noisy distortion seals a passage or fools clearance:** *Adding rock relief narrows a low overhang below capsule height, or non-unit gradients fool naive SDF checks.* **Mitigation:** `Volume.raycast` uses cubic-isolated DDA with cell-face entry guards, `ClearanceGrid` uses a cell-seeded EDT lower bound independent of `|∇d|`, and `check_connected` verifies full capsule poses and exact swept-capsule transitions against AABB-indexed `SurfaceIndex` triangles, reporting `blocked_at` so generators can reject or locally widen the route.
- **Pre-mortem — lighting leaks, chunk seams, or physics snags:** *Sunlight leaks through an uncapped cave ceiling, chunk borders show normal seams, or capsules catch on chunk seams.* **Mitigation:** Virtual-layer `BorderCap.SolidFaces` (or `MAT_DOUBLE_SIDED`) seals shadows, exact `[-1, +2]` gradient and `[-1, +1]` face halos make chunk normals bit-identical, and `merge_welded` feeds one welded `TriangleMesh` to Jolt so `mEnhancedInternalEdgeRemoval` smooths every seam.
- **Rounded sharp features & saddle pinches:** Naive Surface Nets rounds sharp 90° edges (features smaller than ~`1.5 × voxel_size` round or vanish) and emits 1 vertex per active cell, so diagonal saddles create pinched non-manifold vertices (counted in `ExtractStats.pinch_cells` / `non_manifold_edges`). Games needing crisp architectural edges should compose `packages/geo` or scene props alongside the voxel volume.
- **Discretized connectivity paths:** `check_connected` searches voxel cell centers (with exact resting heights and swept-capsule transitions), so a tight passage whose only valid centerline weaves strictly between cell centers by `< 0.5 × voxel_size` can be conservatively rejected (false negative). Choosing `voxel_size <= 0.5 * agent_radius` keeps this margin small.
- **Jolt 21-bit quantization & single-collider trade-off:** Jolt quantizes `TriangleMesh` vertices internally (`MeshShape.cpp:95`), so extreme volume extents or sub-millimetre sliver triangles can differ slightly from Ring 0 `SurfaceIndex`; keeping volumes within bounded cave/arch sizes (`<= 512 m`) keeps quantization well below `0.3 mm`.
- **No runtime excavation or streaming LOD in v1:** Re-meshing and rebuilding a 100K-triangle Jolt collider takes tens of milliseconds (~55 ms measured in ADR 0040); runtime digging or infinite streaming requires a follow-up ADR backed by measured triggers.
- **Cross-platform FMA determinism:** Polynomial/hash math avoids `sin`/`cos`/`exp`, but CPU fused multiply-add contraction differences between x86-64 AVX2 and ARM64 are unverified in Blood 0.0.25 until checked by the Slice 1 checksum in `compat/checks.toml`.

## As built

### Slice 1

### Slice 2

### Slice 3

### Slice 4
