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

### 1. Colliders: shapes made from points

- `platform.ColliderId` names a shape that the world keeps, for any number of bodies. Three calls on `platform.Physics` make one:
  - `add_convex_hull(points, convex_radius)`: 4 to 1,024 points that are not all in one plane.
  - `add_triangle_mesh(vertices, indices)`: its front, the only side that stops anything, is where the corners go round counterclockwise. Triangles without an area and those given twice are left out.
  - `add_heightfield(samples, sample_count, offset, scale)`: sample x of row z is at `offset + scale * (x, height, z)`. Heights are kept in 16 bits: Jolt's 8 were 4 mm off on a slope of one metre.
- `platform.Shape` has a `collider`, 0 for the other kinds, and `ShapeKind` has `ConvexHull`, `TriangleMesh` and `Heightfield`. So bodies of several parts, `rig.Blueprint` and `add_bodies` take them as any other shape. `Shape.hull`, `Shape.mesh` and `Shape.heightfield` write it.
- **The same numbers give the same id** for as long as the collider lives. An `on_reload` that adds its terrain again gets what is there, and nothing leaks. The world compares a hash of 128 bits.
- `remove_colliders` takes one away from new bodies. One that bodies are made of goes with the last of them. Ids have a generation, as those of bodies.
- **Meshes and heightfields are for `.Fixed` bodies,** and not for sensors.
- **What rolls over a mesh does not trip over its seams.** Jolt's plain contacts lifted a ball by 7 mm at the edges between flat triangles and took more than half its speed in two seconds. Bodies with a mesh or heightfield use Jolt's removal of inner edges, which left 1 mm.
- Refusals have a code each: `physics.bad_hull`, `bad_mesh`, `bad_heightfield`, `unknown_collider`, `colliders_full`, `dynamic_mesh_refused` and `bad_cast`.

### 2. `Motion.Kinematic`

- A kinematic body goes only where it is told, and nothing stops it. It pushes and carries bodies that move by themselves, and passes through fixed and other kinematic ones. `capture` gives it an `inv_mass` of 0 and the velocity it moves with.
- **`CMD_MOVE_KINEMATIC`** (`BodyCmd.move_to`) sets where it is after the next step. The world keeps the goal until that step, so its length `dt` is the right one, whatever it is. A body that got there and is given no other goal stops. The same goal every tick lets it sleep. `BodyCmd` has a `tw` for the rotation; a rotation of zeros keeps the present one.
- `CMD_SET_VEL` and `CMD_SET_SPIN` give it a speed that lasts, and take the place of a goal.
- **`CHANGE_MOTION`** with `BodyChange.motion` goes between `Dynamic`, `Upright` and `Kinematic`, under the same id and with its joints:
  - To kinematic: it stands still at once.
  - From kinematic: it keeps the speed it had and gets the inertia of its stored `mass`. A pose in the same change, and `CMD_SET_VEL | CMD_SET_SPIN` in the same tick, throw it. It then flies bit for bit as a body that was never held.
  - A kinematic body may be made with a mass of 0. It then needs `CHANGE_MASS` to be let go.
- **To or from `.Fixed` is refused** with `physics.bad_motion`. Jolt keeps no motion for fixed bodies, and holds them in another part of its tree.

### 3. Contacts

- **One order.** `capture_contacts` is sorted by `body_a`, `body_b` and then by every other number, by its bits. Only contacts that are the same to the bit tie, so threads cannot show. `body_a` has the lower id, and the normal points from it to `body_b`.
- **Nothing stale.** `CHANGE_POSE`, `CMD_TELEPORT` and `CHANGE_MOTION` take the body out of the last step's contacts and overlaps, and out of the `contact_count` and `peak_impulse` of both bodies. Jolt's own cache needs no change: it is kept by the two ids, and is the same for every motion.
- `overlap_sphere` gives each body once, by id. Jolt's own order depends on how its tree came to be.

### 4. Snapshots (format 5)

- A snapshot has the colliders with their ids and generations, kinematic goals, and motions. It restores bit for bit, also into a world where the same id is another collider.
- **`World.save` holds the shapes, as Jolt writes them.** A restore builds nothing.
- **`World.save_light` holds only their names,** the hashes. The world that made it can restore it, also after the game removed a collider: it keeps the last 256 MiB of those. Another world that lacks one refuses it with `physics.snapshot_incomplete`. `make_whole` turns it into the bytes `save` would have given.
- The runner keeps light ones in memory, for checkpoints, the timeline and tapes. `host.Outside.whole` makes one whole for a take or a crash folder on disk.

| Release build, 10 figures and one collider | light | whole |
|---|---|---|
| Mesh of 100,352 triangles | 24 kB, save 0.02 ms, restore 0.03 ms | 1,360 kB, save 0.43 ms, restore 0.29 ms |
| Heightfield of 512 x 512 | 24 kB, save 0.02 ms, restore 0.02 ms | 996 kB, save 0.28 ms, restore 0.20 ms |
| No collider | 24 kB, save 0.01 ms, restore 0.02 ms | the same bytes |

The timeline keeps a checkpoint for each of its 30 seconds. With that mesh they take 0.7 MB instead of 41 MB. To build the mesh from its points takes 55 ms, and the heightfield 19 ms, both with making the points.

### 5. Seeing them

- `Physics.capture_collider` gives a collider as lines: a hull's edges, or triangles. Of a mesh with more than 2,048 triangles it gives some, spread over all of it, and of a larger heightfield a coarser grid.
- `PhysicsLines` draws them, at most 16,384 lines in one refresh, and allocates nothing once its buffers are large enough. Each triangle of a mesh has a pin on its front, so that a wrong winding shows. Kinematic bodies are violet.
- `World.view` lists the colliders: kind, uses, points, triangles, bytes and bounds.

## Consequences

- Oblong and irregular bodies get their true inertia and uneven bounces.
- Held things, moving platforms and doors keep their `BodyId`.
- Terrain and curved walls use the same `Shape` as everything else, and cost the timeline nothing.
- `platform.Shape`, `ShapeObs`, `BodyChange` and `BodyCmd` grew, so `SAUSAGE_API_VERSION` went up. Older physics snapshots, and takes with them, are refused as another version. Cooked figures from before still load.

## Checks

In `packages/jolt/src`:

- `hull_tests`: a hull of a box's corners weighs and turns as the box. A tilted spindle bounces to one side, spinning, the same after a restore here, and in a world where its id was another hull. Casts and overlaps meet a hull's own faces.
- `kinematic_tests`: a platform goes exactly where it is told and carries a box; sleep and wake; a kinematic sensor; a joint; what is refused; a body let go against one never held; no contact or overlap left after a teleport, a pose or a motion; zero allocations.
- `surface_tests`: a bowl, a hill, flat seams, casts from both sides; one order of contacts over runs and worlds, with bits compared.
- `swept_tests`: 20 balls onto a mesh and a field at 5 to 200 m/s, and the same not swept, of which some fall through; snapshots, also into a world where the body is not swept; a ball held and let go. `examples/sandbox_ragdoll` throws figures at a mesh both ways.
- `collider_tests`: ids, removal, refusals, light and whole snapshots, mass and pairs of figures that change back and forth, and debug lines within their bound and without allocations.

`packages/runner/src/runner_tests.blood` calls all of it through the game library's table.

## Limits

- **A fast body can pass through a mesh or heightfield,** which have no thickness, unless it is `swept`. A ball of 20 cm radius did so at 20 m/s in 9 of 20 drops, and never at 10 m/s. With `BodyDesc.swept` Jolt casts the body along its way (`LinearCast`), and none did at up to 200 m/s. It is a choice for each body, made with it and kept in snapshots, because it costs more and changes how the body moves: in the step of a fast hit it stops where it touches and loses the rest of its way. `rig.Place.swept` is the same for all parts of a figure.
- **`TriangleMesh` and `Heightfield` do not move.** Something hollow that moves is made of up to 64 hulls.
- **A mesh stops only what comes from its front.** `overlap_sphere` finds it from both sides.
- **A hull has at most 256 corners.** Jolt leaves out points beyond that, and those within a millimetre of the others' hull.
- **Hulls cannot be cast.** Cast a box or capsule of about their size.
- **A `.Fixed` or `.Kinematic` sensor does not find `.Fixed` bodies.**
- **A figure's text file cannot name a hull.** Code can put one into a `rig.Blueprint`. A mirrored part has the same hull as its other side, not the mirror image.
- **A light snapshot whose colliders were removed long ago,** more than 256 MiB of them since, no longer restores. It says so.
- **Room for 256 colliders,** beside the 2,048 bodies and 4,096 joints.
