# ADR 0038: Ring 0 Procedural Geometry and Parametric Layout (`packages/geo`)

- **Date:** 2026-12-23
- **Status:** Accepted
- **Refines:** [ADR 0001](0001-three-ring-workspace-and-dependencies.md), [ADR 0017](0017-asset-files.md), [ADR 0027](0027-scoped-assets-and-transitions.md), [ADR 0032](0032-core-math-geometry-and-rng.md)
- **Related:** [ADR 0044](0044-icon-sheets-turntables-and-baked-portraits.md) (3D Turntable Harness)

## Context

Parametric, deterministic 3D geometry and layout generation is a core advantage for both games (procedural arenas, modular buildings, props, terrain features, foliage, vehicles, decals) and agent-driven iteration (editing clean parametric code and visually verifying via turntables).

Today, generating procedural 3D geometry in Sausage requires hand-assembling raw `GSM2` byte buffers ([mesh.blood](../../packages/render/src/mesh.blood)), manually enforcing triangle winding, computing flat vs. crease-smoothed normals, projecting UVs, and reinventing 2D path offsets, arc-length interval cutting, and deterministic spatial scatter in every game.

Keeping this toolbox in a dedicated **Ring 0** package (`packages/geo`) keeps `packages/core` lean while letting procedural builders run at native speed in pure unit tests, off-main-thread background workers, simulation code, and standalone visual generators—with zero GPU, physics, or filesystem dependencies.

## Decision

### 1. Package Boundary: `packages/geo` (Ring 0)

- **Ring 0** (`caps: []`, zero `needs`, zero FFI; depends **only** on `packages/core`).
- Update `AGENTS.md` Hard Invariant #2 to list `packages/geo` alongside `core`, `world`, and `time` in Ring 0.
- All validation errors return structured `core.Diagnostic` (`code`, `field`, `expected`, `actual`, `fix`); no `NaN` or `Inf` vertices ever leave `geo`.

### 2. Procedural Mesh Builder (`geo.MeshBuilder`)

Builds indexed triangle meshes matching Sausage's `GSM2` vertex layout (`pos: V3, normal: V3, uv0: V2, uv1: V2`, optional skinning defaults to unskinned):

- **Submesh groups (`outlined` vs `bare`):** `MeshBuilder` tracks whether triangles belong to the **outlined/shadow-casting** group or the **bare** group (e.g., translucent/unoutlined faces), automatically packing `outlined` indices first and `bare` indices second on `to_gsm2()`—matching [mesh.blood](../../packages/render/src/mesh.blood) exactly.
- **Primitives:**
  - `add_quad(a, b, c, d, outward_hint)`
  - `add_polygon(pts_3d, normal)` (ear-clipping triangulation for arbitrary simple concave/convex polygons)
  - `add_box(center, size, rot)`
  - `add_prism(base_2d, height, caps)`
  - `add_cylinder(radius_bottom, radius_top, height, segments, caps)` (covers cones when one radius is `0`)
  - `add_capsule(radius, length, rings, segments)`
  - `add_sphere(radius, rings, segments)`
  - `add_lathe(profile_rz: [core.V2], segments, caps)` (essential for rotational props, bowls, domes, projectiles, columns)
  - `add_tube(path_3d: [core.V3], radius, segments, closed)`
- **Modeling operations:**
  - `extrude_2d(profile: [core.V2], height: f32, caps: CapMode)`
  - **`sweep_profile(path: Path2D_or_3D, profile_2d: [core.V2], join: Miter | Bevel, closed: bool, caps: CapMode)`** — sweeps an arbitrary 2D cross-section along an open or closed path with clean miter/bevel corners (tiered seating bowls, walls, railings, trim, curbs, ribbons, roads).
  - `subdivide_midpoint(iterations)`
  - `mirror(plane: core.Plane)` (flips winding automatically to preserve outward normals)
  - `transform(mat: core.Mat4)` (handles negative-determinant reflections by flipping winding and transforming normals by inverse-transpose)
  - `merge(other: MeshBuilder)` (merges into matching outlined/bare buckets)
- **Normals & outward winding:**
  - `enforce_winding(hint: WindingHint)` (outward reference normal, away-from-origin/axis, or signed volume > 0 for closed shells).
  - `compute_normals(mode: Flat | Smooth | Crease(angle_deg: f32))` — `Crease(40.0)` splits shared vertices only across edges sharper than `angle_deg`, giving crisp stylized hard edges on bevels while keeping curved surfaces smooth.
- **UV projection & palette-swatch helper:**
  - `project_planar(axis, scale, offset)`, `project_box(scale)` (per-face axis-aligned projection), `project_cylindrical(axis, radius_scale, height_scale)`.
  - **`set_palette_swatch(swatch_idx: u32, cols: u32, rows: u32, channel: Uv0 | Uv1)`**: maps UV coordinates to exact **pixel centers** `((col + 0.5) / cols, (row + 0.5) / rows)` so nearest-filtered palette textures never bleed across swatch boundaries.
  - Explicit `uv1` channel writers for secondary decal/panel mapping.
- **Validation, stats & zero-disk GPU upload:**
  - `validate() -> MeshStats fails { core.Diagnostic }`: filters degenerate zero-area triangles (counted in `MeshStats.dropped_degenerate`), rejects non-finite coordinates (`geo.non_finite_vertex`), computes exact `Aabb`, vertex/triangle counts, and outlined/bare index split.
  - **`to_gsm2() -> Vec<u8> fails { core.Diagnostic }`**: encodes directly into `GSM2` binary format in memory. Games hand the bytes straight to `platform.Render.load_mesh(bytes)`—zero temporary files on disk, compatible with off-thread worker construction and `assets.AssetScope` teardown (`Render.release_mesh`, [ADR 0027](0027-scoped-assets-and-transitions.md)).

### 3. Parametric 2D Layout, Intervals & Spatial Placement (`packages/geo`)

General-purpose deterministic geometry primitives for architectural/environment layout:

#### A. Analytic 2D Path (`geo.Path2D`)
- Composed of exact **Line** and **CircularArc** segments (closed or open) — e.g. rounded rectangles, racetracks/ovals, corridors, rings.
- **Arc-length parameterization:** `total_length() -> f32`, `sample_at(s: f32) -> PathSample { pos: V2, tangent: V2, normal: V2, curvature: f32 }` (with `normal` pointing strictly outward).
- **Outward parallel offset:** `offset(dist: f32) -> Path2D fails { core.Diagnostic }` offsets lines and circular arcs analytically, clamping/trimming collapsed inward arcs cleanly and detecting self-intersections (`geo.self_intersecting_offset`).
- `to_polyline(max_chord_err: f32) -> Vec<core.V2>` adaptively discretizes arcs to a geometric error tolerance.

#### B. 1D Interval Set (`geo.IntervalSet1D`)
- Normalized, sorted, disjoint half-open intervals `[start, end)` along a path or span (`0..total_length`, optional periodic wrap for closed loops).
- Operations:
  - `from_range(start, end)`
  - `cut(start, end)` — boolean subtraction (for openings, doorways, aisles, gaps, tunnels)
  - `add(start, end)` — boolean union
  - `clamp(min_s, max_s)` / `inset(margin)`
  - **`pack_items(item_width: f32, min_gap: f32, end_margin: f32) -> Vec<f32>`** — deterministically packs the maximum count of evenly spaced item centers inside each remaining interval (returning center `s` positions).
  - `total_length() -> f32`, `spans() -> [Interval1D]`.

#### C. Deterministic Spatial Placement & Sightline Checks
- **2D Polygon & Exclusion Queries:** point-in-polygon, distance-to-edge, signed area/winding.
- **Deterministic Poisson / Min-Distance Scatter:** `scatter_poisson(bounds_poly, exclusions: [[core.V2]], min_dist: f32, max_count: u32, mut rng: core.Rng) -> Vec<core.V2>` using Bridson-style grid sampling backed strictly by `core.Rng` (cross-platform identical).
- **Overlap Rejection (`geo.Obb2` / `geo.Aabb`):** 2D SAT oriented-box intersection (`Obb2.intersects`) and 3D `Aabb` overlap queries for collision-free prop placement with explicit rejection reasons (`PlacementReject { Overlap | OutOfBounds | Excluded | SightlineBlocked }`).
- **Camera Sightline Validation:** `check_sightlines(rays: [core.Ray], max_t: f32, blockers: [core.Aabb]) -> SightlineReport` checks candidate architectural volumes against a set of sample camera sightlines before meshing.

#### D. Named Hierarchical RNG Streams
- Add `core.Rng.fork_str(r: core.Rng, name: str) -> core.Rng` (in `packages/core` or re-exported by `packages/geo`) hashing `name` with a pinned 64-bit FNV-1a/wyhash into `core.Rng.fork(tag)` so generators can write `let props_rng = seed.fork_str("props")` without risking order-dependent seed shifts when new sub-generators are added.

### 4. Built-In Observability

- `MeshBuilder.stats()` (`@derive(std.Json)`): vertex count, triangle count, outlined/bare split, `Aabb`, degenerate triangles filtered.
- `Path2D.debug_lines(y: f32, color)` and `IntervalSet1D.debug_lines(path, y, color)` emit pure `core.V3` segment pairs (adaptable to `platform.DebugLine` in Ring 1) so parametric layout paths, cut intervals, exclusion zones, and placement rejections visualize directly in dev overlays.
- Pairs directly with `observe.Turntable` ([ADR 0044](0044-icon-sheets-turntables-and-baked-portraits.md)) to inspect any generated mesh in a 6-angle PNG contact sheet.

## Consequences

- Procedural 3D generators become concise, deterministic, pure-Blood Ring 0 code that uploads directly to the GPU without temp files or external DCC exports.
- Off-thread procedural generation is trivial: a background worker builds Ring 0 `Vec<u8>` (`GSM2`) buffers and hands finished bytes to the main thread for frame-budgeted `Render.load_mesh` upload and `AssetScope` ownership.
- Zero `allow_ffi`, zero engine-service coupling, and millisecond test turnaround for geometry math.

## Checks

- `packages/geo` unit tests:
  - Every primitive and modeling op (`extrude_2d`, `sweep_profile` open/closed miter & bevel, `lathe`, `mirror`, `transform`, `merge`) verified for: finite values, outward winding (positive signed volume on closed shells), valid `render.check_mesh(builder.to_gsm2())`, expected `Aabb`, and crease-angle normal splits (`40°` cube = sharp, `40°` 24-seg cylinder sides = smooth with sharp caps).
  - `palette_uv` exact pixel-center check across grid dimensions.
  - `Path2D` line+arc length, normal orthogonality, outward offset accuracy, and self-intersection diagnostic.
  - `IntervalSet1D` cut/union/wrap/pack invariants (no overlaps, exact gap/margin guarantees).
  - `scatter_poisson` minimum-distance invariant, exclusion-zone respect, and cross-run determinism for identical `core.Rng` seeds.
  - `Obb2` SAT intersection and `check_sightlines` hit/miss coverage.
- Render proof: build a multi-part procedural assembly with `geo.MeshBuilder`, upload via `to_gsm2()` → `Render.load_mesh`, and render a 6-view `observe.Turntable` PNG with zero skipped meshes.

## Limits

- **No CSG booleans (3D mesh union/subtraction) in v1.** Boolean subtraction is provided in 1D (`IntervalSet1D`) and 2D profile/polygon construction, which handles architectural openings cleanly without fragile 3D mesh CSG topology.
- **Static geometry focus:** `to_gsm2()` emits unskinned meshes (`joints = 0`); skinned procedural meshes can be added later if a game needs them.
- **No automatic mesh decimation/simplification in v1.** Parametric LODs are generated cleanly by passing a lower detail level (`segments`, `chord_err`, simplified profile) into the same builder.
