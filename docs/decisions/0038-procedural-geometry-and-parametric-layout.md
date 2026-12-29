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
- All validation errors return structured `core.Diagnostic` (`code`, `field`, `expected`, `actual`, `fix`); no `NaN` or `Inf` vertex ever leaves `to_gsm2()`.

### 2. Procedural Mesh Builder (`geo.MeshBuilder`)

Builds indexed triangle meshes in the `GSM2` vertex layout (`pos`, `normal`, `uv0`, `uv1`, and no joints).

- **Parts:** every operation (`transform`, `mirror`, colors, projections, normals) works on all that is in a builder. So a part is made in a builder of its own, and `merge` puts it into the whole. An operation that fails leaves the builder as it was.
- **Groups:** each triangle is `Outlined` or `Bare` (`set_group`, `regroup`). `to_gsm2()` writes the outlined indices first, as [mesh.blood](../../packages/render/src/mesh.blood) reads them.
- **Where shapes are:** a prism, a cylinder and a lathe stand on y = 0; a sphere and a capsule have their middle at the origin; an extruded outline goes from z = 0 toward the viewer. `transform` and `translate` place them.
- **Primitives:**
  - `add_quad(p, q, r, s, outward_hint)`; `add_polygon(points, normal)`: ear clipping of any simple polygon, hollow corners and corners in a straight line included. It takes the best ear and not the first, and needs no order of the corners.
  - `add_box(center, size, rot)`, `add_prism(base_2d, height, caps)` for an outline on the ground, and `extrude_2d(profile, height, caps)` for an upright one.
  - `add_cylinder(radius_bottom, radius_top, height, segments, caps)`, a cone when one radius is 0; `add_sphere(radius, rings, segments)`; `add_capsule(radius, length, rings, segments)`.
  - `add_lathe(profile_rz, segments, caps, crease_deg)`: up or down, open, on the axis, or back to its first point as a ring. It finds the outside by the volume.
  - `add_tube(path_3d, radius, segments, closed, caps)`: its frames do not twist, and a closed one spreads what it needs to meet itself.
- **Sweeps:** `sweep_profile(path: [core.V3], profile_2d, SweepOptions { join, closed, caps, up, open_profile, crease_deg })`, and `sweep_along(path: Path2D, y, profile_2d, options, max_chord_err)`, whose profile's x points along the path's outward normal.
  - The profile stays level. Where the path is vertical, the side is carried over.
  - `Join.Miter` falls back to a bevel at corners that would reach out more than 4 times. A bevel cuts only the outer side; the inner side keeps one shared edge, so nothing overlaps.
  - A bend that is too tight for the inside of the profile is `geo.sweep_folds`, and a half turn is `geo.path_turns_back`.
  - `open_profile`, or a profile of two points, makes a sheet: a road or a ribbon.
- **Operations:** `subdivide_midpoint(iterations)`, `mirror(core.Plane)`, `transform(core.Mat4)`, `translate`, `merge`, `flip`. A reflection turns the winding, and normals go by the inverse transpose. A matrix that flattens the mesh or has a perspective is refused.
- **Normals and winding:**
  - `compute_normals(Flat | Smooth | Crease { angle_deg })`. Corners count by their angle, so how a flat side is cut does not show. Faces are neighbours when their corners are in exactly the same places, so a seam in the texture is no seam in the light.
  - Every shape has its normals from the start, by a crease of 40 degrees: a cylinder is round from 9 segments on, and a pencil with 6. Balls are always round.
  - `enforce_winding(Toward { dir } | AwayFrom { point } | AwayFromAxis { point, axis } | Closed)`. `Closed` makes the faces of each shell agree over their edges, and then turns its outside out. An open shell is an error.
- **Texture coordinates:** (0, 0) is the top left, pictures stand upright and are never mirrored. Boxes and round shapes have a whole picture; prisms, polygons and sweeps have metres. `project_planar`, `project_box`, `project_cylindrical`, `write_uv` with a closure, and `set_palette_swatch` (exact pixel centers) each take the channel, `Uv0` or `Uv1`.
- **Out:** `stats()` never fails and gives counts, the group split, the `Aabb`, dropped triangles, broken vertices and open edges (0 for a closed solid). `validate()` gives the same or an error: `geo.non_finite_vertex`, `geo.empty_mesh`, `geo.no_normals`. `to_gsm2()` gives the bytes for `platform.Render.load_mesh`, without triangles that have no area and vertices that nothing uses.

### 3. Parametric 2D Layout, Intervals and Placement

On the ground, a `V2` is (x, z). Seen from above, a path's normal is to the right of the way, and on a closed path always outward.

- **`geo.Path2D`:** lines and arcs of circles, from `new(pieces, closed)`, `polyline`, `rounded` (an arc in every corner), `rounded_rect` and `circle`.
  - `total_length`, `area`, `distance_to`, `sample_at(s)` (position, tangent, normal, curvature; allocates nothing), and `to_polyline(max_chord_err)`.
  - `part(from, to)` is a stretch of it as an open path, with the normal on the same side: a wall between two gates.
  - `offset(dist)` keeps lines and arcs exact and corners sharp (rounded past the miter limit). Arcs and sides that get too short on the way in go, and their neighbours meet. Nothing left is `geo.offset_collapsed`; a result that crosses itself, or comes nearer to the old path than `dist`, is `geo.self_intersecting_offset`.
- **`geo.IntervalSet1D`:** half-open stretches, sorted and apart, on a line (`from_range`) or a loop (`around`, `of_path`), where a stretch may go over the start. `cut`, `add`, `clamp`, `inset`, `contains`, `spans`, `total_length`, and `pack_items(item_width, min_gap, end_margin)`: as many as fit in each stretch, spread evenly. Around a whole loop there are no ends, and the last gap is like the others. `min_gap` holds within a stretch, not across a cut that is narrower.
- **Polygons:** `signed_area`, `contains_point`, `distance_to_edge`, `polygons_overlap`, `triangulate`.
- **`scatter_poisson(bounds_poly, exclusions, min_dist, max_count, mut rng)`:** Bridson's way, without a sine or cosine, so that every machine gets the same points. It fills the whole area, pieces that an exclusion cuts off too, and then takes `max_count` from everywhere rather than from around the first point.
- **`geo.Obb2`** (2D separating axes), **`geo.Volume`** (an `Obb2` with a bottom and a top), and **`geo.Placement`**: bounds, exclusions, rays to keep visible, and what stands. `place(volume)` puts it there or gives a `PlacementReject { OutOfBounds | Excluded { zone } | Overlap { with } | SightlineBlocked { ray } }`. Boxes along the axes are `core.Aabb`; there is no second one.
- **`check_sightlines(rays, max_t, blockers: [core.Aabb])`:** the first blocker of each ray, and how many are clear or point nowhere.
- **`core.Rng.fork_str(name)`** in `packages/core`: a fork by the 64-bit FNV-1a hash of the name, pinned by a test.

### 4. Built-In Observability

- `MeshStats` is JSON, and `format()` a line of text. `IntervalSet1D` has both too, and `Placement` is JSON with its last rejections.
- `Path2D`, `IntervalSet1D`, `Volume` and `Placement` have `debug_lines`, and there is `polygon_lines`. They give `geo.LineSegment { a, b, color }`, whose parts are those of `platform.DebugLine`; a Ring 1 caller copies them over.
- `examples/geo_proof` builds a place of 19 000 triangles, loads it from memory, and writes a labelled sheet from six sides. It uses cameras of its own; `observe.Turntable` ([ADR 0044](0044-icon-sheets-turntables-and-baked-portraits.md)) can take any `geo` mesh the same way.

## Consequences

- Procedural 3D generators become concise, deterministic, pure-Blood Ring 0 code that uploads directly to the GPU without temp files or external DCC exports.
- Off-thread procedural generation is trivial: a background worker builds Ring 0 `Vec<u8>` (`GSM2`) buffers and hands finished bytes to the main thread for frame-budgeted `Render.load_mesh` upload and `AssetScope` ownership.
- Zero `allow_ffi`, zero engine-service coupling, and millisecond test turnaround for geometry math.

## Checks

- `packages/geo`: closed shells (no open edge, volume above 0, normals on the outer side) for every primitive and operation, both joins, open and closed paths, vertical loops, a closed knot, slopes, and reflections; bounds and volumes by their formulas; crease splits below, at and above the angle; palette pixel centers for all grids up to 8 by 8; pictures that are not mirrored; and a diagnostic with a fix for each kind of bad input.
- Over random input, by seed: triangulation covers a star once; sweeps and tubes along any path are closed or refused; offsets are at their distance or refused; packed items keep their gaps and no more would fit; `Obb2.intersects` agrees with the overlap of polygons.
- Sampling a path and asking an interval set allocate nothing (`@budget(max_heap_allocs: 0)`).
- `examples/geo_proof`: `render.check_mesh` takes every shape, since `geo` cannot see `render`; the same seed gives the same bytes; and the six views skip no mesh.

## Limits

- **No CSG booleans (3D mesh union/subtraction) in v1.** Boolean subtraction is provided in 1D (`IntervalSet1D`) and 2D profile/polygon construction, which handles architectural openings cleanly without fragile 3D mesh CSG topology.
- **Static geometry focus:** `to_gsm2()` emits unskinned meshes (`joints = 0`); skinned procedural meshes can be added later if a game needs them.
- **No automatic mesh decimation/simplification in v1.** Parametric LODs are generated cleanly by passing a lower detail level (`segments`, `chord_err`, simplified profile) into the same builder.
- **A sweep may cross itself** where two far parts of its path come near each other. Only bends that fold are found.
- **Polygons have no holes.** A ring is a sweep along a closed path, or a lathe.
- **Neighbours share exact positions.** Two parts that only almost touch are not smoothed or counted as closed together.
- **The same bytes on every machine** are certain for the points of `scatter_poisson` and for the dice. Round shapes use sine and cosine, whose last bit may differ between machines.
