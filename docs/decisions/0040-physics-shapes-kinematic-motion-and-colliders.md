# ADR 0040: Physics Shapes, Kinematic Motion, and Static Mesh Colliders

- **Date:** 2026-12-23
- **Status:** Accepted
- **Refines:** [ADR 0009](0009-physics-snapshots.md), [ADR 0012](0012-articulated-physics.md), [ADR 0019](0019-areas-and-triggers.md)

## Context

`packages/jolt` ([ADR 0012](0012-articulated-physics.md) + [ADR 0019](0019-areas-and-triggers.md)) already handles batched rigid/articulated physics, 6DOF/SwingTwist/Hinge motors, runtime layer/mask/pair/mass changes (`BodyChange`), sensors, casts, and deterministic snapshots at ~0.5 ms median for 22 articulated figures.

Four concrete gaps remain—explicitly noted in ADR 0012's Limits—that block oblong/irregular projectiles, held-vs-released dynamic objects, moving obstacles, and non-flat arenas:

1. **No `ConvexHull` collision shape:** Only `Box`, `Sphere`, and `Capsule` exist in [physics.blood](../../packages/platform/src/physics.blood). Oblong projectiles (lathe/prolate spheroid profiles) and irregular dynamic props bounce and spin unnaturally when approximated by a sphere or capsule.
2. **No `Motion.Kinematic` or runtime motion transitions:** `platform.Motion` only has `Dynamic`, `Fixed`, and `Upright`. Games cannot cleanly switch a body between *held/carried* (kinematic, no physics push, optional disabled collision) and *free flight* (dynamic with exact release pose, linear velocity, and angular spin) without deleting and recreating the body—or animate moving platforms/obstacles.
3. **Contact ordering & stale-contact semantics:** Jolt runs broadphase/narrowphase across worker threads, so raw contact listener collection order can vary unless canonically sorted. Likewise, teleporting or switching a body from kinematic to dynamic must not leak stale prior-tick contacts into the release tick.
4. **No static `TriangleMesh` or `Heightfield` colliders:** Sculpted terrain (hills, berms, dunes) and curved architectural collision shells cannot be represented cleanly with primitive boxes alone.

## Decision

### 1. Batched `ConvexHull` Collision Shape (`platform.Physics` + `packages/jolt`)

- Extend `platform.ShapeKind` with **`ConvexHull`**.
- Keep the batched single-FFI-call discipline (Hard Invariant #2) by introducing a hull-point payload on `add_bodies` (or a dedicated batched `add_convex_bodies` / `add_hull_shape` handle so existing `add_bodies` callers stay clean):
  - **Preferred design (reusable shape handles for non-primitive geometry):**
    ```blood
    @repr(C) @derive(Copy, Eq, std.Json, bind.Pack, core.HotState)
    pub struct ColliderId { pub raw: u32 = 0u32 }
    ```
    Add three batched/explicit shape creators on `platform.Physics`:
    - `add_convex_hull(points: [core.V3], convex_radius: f32) -> ColliderId` (builds a Jolt `ConvexHullShapeSettings` once, shareable across any number of dynamic or static bodies, and serialized in snapshots).
    - `add_triangle_mesh(vertices: [core.V3], indices: [u32]) -> ColliderId` (builds a Jolt `MeshShapeSettings` for static/fixed environment shells).
    - `add_heightfield(samples: [f32], sample_count: u32, offset: core.V3, scale: core.V3) -> ColliderId` (builds a Jolt `HeightFieldShapeSettings` for sculpted terrain).
    - `remove_colliders(ids: [u32]) -> u32` (generation-checked release once no body references the collider; referenced colliders stay alive until their last body is removed).
  - Reference `collider: u32` (optional field on `platform.Shape` when `kind` is `.ConvexHull`, `.TriangleMesh`, or `.Heightfield`, `0` for primitives) so compound bodies, `rig.Blueprint`, and `add_bodies` all reuse the exact same `Shape` struct!
  - **Validation:** Reject fewer than 4 non-coplanar points, non-finite coordinates, degenerate/out-of-bounds triangle indices, or dynamic motion on `TriangleMesh`/`Heightfield` with structured `core.Diagnostic` (`physics.bad_hull`, `physics.dynamic_mesh_refused`, `physics.bad_heightfield`).

### 2. `Motion.Kinematic` and Runtime `CHANGE_MOTION`

- Add **`Kinematic`** to `platform.Motion` (`Dynamic`, `Fixed`, `Upright`, `Kinematic`).
- Add **`CHANGE_MOTION: u32 = 128u32`** and `motion: Motion` to `platform.BodyChange`, plus **`CMD_MOVE_KINEMATIC`** on `platform.BodyCmd` (invoking Jolt's `BodyInterface::MoveKinematic(id, pos, rot, dt)` so moving kinematic platforms/obstacles impart accurate contact velocity to resting dynamic bodies).
- **Dynamic ↔ Kinematic transition contract:**
  - Switching `Dynamic → Kinematic` zeroes linear/angular velocity, sets `EMotionType::Kinematic`, and stops gravity/solver integration while preserving the `BodyId`.
  - Switching `Kinematic → Dynamic` restores `EMotionType::Dynamic` (recomputing mass/inertia from the body's stored `mass` if needed), wakes the body, and allows `CHANGE_POSE` + `CMD_SET_VEL | CMD_SET_SPIN` in the same tick to launch the object cleanly.
  - **Stale-contact drain guarantee:** Any `CHANGE_POSE`, `CMD_TELEPORT`, or `CHANGE_MOTION` transition clears/suppresses contact records involving that body from before the transition so gameplay never reads a ghost contact on the first tick after teleport or release.

### 3. Deterministic Contact Ordering

- `jolt.Live.capture_contacts(mut out: [ContactObs]) -> u32` canonically sorts the captured contact slice before returning:
  - Normalize `(body_a, body_b)` ordering (or sort by `(body_a, body_b, quantized px, py, pz, impulse)`), guaranteeing identical contact order regardless of Jolt worker-thread scheduling.
  - Documented as an explicit `platform.Physics` contract so gameplay and simulation never have to re-sort or guard against thread-order nondeterminism.

### 4. Snapshots & Debug Visualization (`PhysicsLines`)

- **Snapshots (format 3, refines ADR 0009 & ADR 0012):**
  - Serialize registered `ColliderId` definitions (hull points, mesh vertices/indices, heightfield samples) and `Motion.Kinematic` states so Loop-Tape, Rolling DVR, and `sausage dev` hot-reload restore convex hulls, kinematic obstacles, and terrain colliders bit-for-bit.
- **Debug Overlays (`platform.PhysicsLines` & `World.view`):**
  - `capture_shapes` and `PhysicsLines` render convex hull edges (from Jolt's generated hull faces) and optional wireframe bounds/triangles for static mesh/heightfield colliders so agents and developers can visually verify custom colliders in dev builds.

### 5. Phased Landing Within M1 / M3

- **Phase 1 (M1 required):** `ColliderId` + `ConvexHull`, `Motion.Kinematic` + `CHANGE_MOTION` + `CMD_MOVE_KINEMATIC`, stale-contact drain contract, deterministic `capture_contacts` sorting, and snapshot format 3.
- **Phase 2 (M3 venues):** `add_triangle_mesh` and `add_heightfield` behind the exact same `ColliderId` + `ShapeKind` ABI (zero breaking changes to `platform.Physics` when Phase 2 lands).

## Consequences

- Oblong projectiles and irregular rigid props get true convex-hull physics (accurate inertia tensor and asymmetric bounces) while keeping the batched `@repr(C)` FFI boundary intact.
- Held objects, moving platforms, and animated dynamic/leg mass toggles work cleanly on stable `BodyId`s without recreate churn or stale-contact bugs.
- Deterministic contact ordering removes a subtle multi-threading divergence source from replays and differential oracles.
- Static terrain and curved architectural shells plug cleanly into the same `ColliderId` vocabulary without redesigning `BodyDesc`.

## Checks

- `packages/jolt` native test suite (`bodies_tests`, `snapshot_tests`, `world_tests`):
  - **ConvexHull proof:** build an oblong lathe hull (e.g. 24-vertex prolate ellipsoid), drop it at an oblique angle onto a static floor, assert asymmetric bounce/spin, valid `capture_mass` inertia tensor, and exact snapshot save/restore round-trip.
  - **Dynamic ↔ Kinematic proof:** toggle a body `Dynamic → Kinematic` (verify zero gravity fall and layer/contact suppression) → `MoveKinematic` (verify it carries/pushes a dynamic box on top of it) → `Kinematic → Dynamic` with `CHANGE_POSE` + `CMD_SET_VEL | CMD_SET_SPIN` (verify exact release trajectory and zero stale contacts from prior resting spot).
  - **Dynamic mass & pair toggle proof:** verify `CHANGE_MASS` (0.1× ↔ 1.0×) and runtime `set_pairs` exclusion toggles on an articulated figure keep joints stable and survive snapshot restore.
  - **Deterministic contact ordering proof:** multi-body heap stepped repeatedly across runs produces identical `capture_contacts` ordering.
  - **Phase 2:** `TriangleMesh` ramp/bowl and `Heightfield` hill collision + raycast + snapshot restore tests.
  - Guard hot-tick `change_bodies`, `flush`, `step`, `capture`, and `capture_contacts` with `@budget(max_heap_allocs: 0)`.

## Limits

- **`TriangleMesh` and `Heightfield` are static-only (`Motion.Fixed`).** Passing them to `Dynamic`, `Upright`, or `Kinematic` bodies is refused with `physics.dynamic_mesh_refused`; dynamic concave objects should use compound `ConvexHull` parts (up to 64 parts per body).
- **Hull vertex cap:** Jolt's `ConvexHullShape` recommends ≤ 256 hull vertices; inputs over 1,024 points are refused with a diagnostic advising simplification.
- **Body/joint capacity:** Default limits (`2,048` bodies, `4,096` joints, `256` custom `ColliderId`s) comfortably cover 22+ articulated figures plus props and arena shells; configurable via `jolt.Config` if a future game needs more.
