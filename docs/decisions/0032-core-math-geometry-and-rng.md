# ADR 0032: Core Math, Geometry Primitives, Picking, and Deterministic RNG

- **Date:** 2026-12-23
- **Status:** Accepted
- **Builds on:** [ADR 0002](0002-hot-state-and-checkpoint-spine.md), [ADR 0010](0010-record-and-loop.md), [ADR 0012](0012-articulated-physics.md), [ADR 0025](0025-camera-rig.md)
- **Amended by:** [ADR 0101](0101-hot-state-save-and-load.md) (the engine's types save with `core.HotState` and no longer derive `bind.Pack`)

## Context

`core` had `V3.lerp` but no `V2.lerp`, no ray, no way from a mouse to the world, and no dice. Every game then writes its own, and gets the same details wrong: NaN from a zero vector, a picking ray that disagrees with the renderer, and a global random generator that breaks replays.

## Decision

All of it is Ring 0 (`packages/core`: `caps: []`, zero `needs`, zero FFI), except picking, which needs `platform.Camera`.

### 1. Everyday helpers (`math.blood`)

- **`V2`:** `normalized`, `lerp`, `distance`, `distance_sq`, `angle`, `rotate`, `perp`, `clamp_len`, `reflect`, `min`, `max`, `is_finite`.
- **`V3`:** `distance`, `distance_sq`, `reflect`, `project`, `angle`, `clamp_len`, `move_towards`, `min`, `max`, `is_finite`.
- **`Quat`:** `from_euler` / `to_euler`, `look_rotation`, `from_to`, `slerp`, `inverse`, `dot`, `forward` / `right` / `up`.
- **`Transform`:** `inverse`, `unapply_point`, `lerp`. **`Color`:** `lerp`, `from_hsv` / `to_hsv`, `with_alpha`, `mul`, `tint`, `luminance`. **`Rect`:** `intersects`, `intersection`, `expand`, `center`, `size`.

Conventions, each said once in the code:

- **Euler angles are radians in a `V3`, one for each axis,** with the order named: `EulerOrder.Yxz` (yaw, pitch, roll) or `.Xyz`. Each turn is about the axes the ones before left behind.
- **`forward` is +Z,** as figures face ([ADR 0024](0024-figures-as-text-files.md)), so `right` is -X. Cameras look along -Z and have no quaternion.
- **`Transform.inverse` is exact for an even scale only.** An uneven one has no inverse that is a `Transform`: use `unapply_point` or `Mat4.inverse`.
- **Hue is in degrees.** Colors mix as sRGB numbers, as in a paint program.

### 2. Geometry and curves (`geometry.blood`, `mat4.blood`)

```blood
pub struct Ray { origin: V3, dir: V3 }          // at
pub struct Plane { normal: V3, d: f32 }         // through, signed_distance, intersect_ray
pub struct Aabb { min: V3, max: V3 }            // new, center, extents, contains, intersects, expand_point, intersect_ray
pub struct Sphere { center: V3, radius: f32 }   // contains, intersects, intersect_ray
pub struct Mat4 { x: V4, y: V4, z: V4, w: V4 }  // from_transform, perspective, look_at, mul, transform_point, inverse
```

- All are ~~`@repr(C) @derive(Copy, Eq, std.Json, bind.Pack, core.HotState)`~~ `@repr(C) @derive(Copy, Eq, std.Json, core.HotState)`, since [ADR 0101](0101-hot-state-save-and-load.md), with defaults for every field.
- **`intersect_ray` returns `Option<f32>`,** a `t` for `Ray.at`: never behind the ray, 0 from the inside.
- **`Mat4` is four columns, not an array,** because `core.HotState` refuses arrays ([ADR 0005](0005-hot-reload-seam-as-built.md)). In memory it is the 64 bytes a shader takes, for a right-handed world and depth 0 to 1, as the renderer has it.
- `V2` / `V3` have `cubic_bezier` and `catmull_rom`.

### 3. `core.Rng`

PCG32, as 16 bytes of ordinary game state. There is no global one.

```blood
let r = core.Rng.from_seed(7u64)
let loot = r.fork(3u64)            // takes nothing from r
let die = loot.range_i32(1i32, 7i32)
```

- **Also:** `with_stream`, `next_u32`, `next_u64`, `f32_01`, `range_f32`, `chance`, `in_unit_circle`, `on_unit_sphere`.
- **`fork(tag)` leaves the parent alone,** so the order of forks does not matter and a new one changes no other. The same tag from the same parent state gives the same stream: keep one root to fork from.
- **`range_i32(a, b)` is `a..b`,** without `b` and without bias. `range_f32` is between its ends.
- **Every call takes at least one number,** also `chance(0)`. Tuning a chance does not move the dice of what comes after.
- **The same on every machine:** discs and spheres are drawn with multiplication and a square root, not with sine and cosine, whose last bit differs. The seed mixer is in `core`, not the standard library, and a test pins its numbers: they are in players' saves.

### 4. Picking (`packages/ui/src/project.blood`)

```blood
pub fn screen_to_world_ray(cam: platform.Camera, view_w: f32, view_h: f32, sx: f32, sy: f32) -> Option<core.Ray>
```

- The inverse of `ui.project_world`, in pixels from the pane's corner. It is next to it in Ring 1, as Ring 0 cannot name a camera.
- `platform.Cast.along(ray, reach)` hands it to `platform.Physics.cast`.
- **One source for the camera's axes:** `platform.view_axes`. The renderer, `project_world` and the ray all use it, so they cannot drift apart. It honors `Camera.roll_deg`, which [ADR 0025](0025-camera-rig.md) planned and this adds: positive tilts the camera clockwise.

### 5. No NaN, no allocation

- **What has no answer gives zero, the identity or `.None`,** as each function's comment says. Finite numbers in never give NaN out. This is math on a hot path, not an authoring boundary: whoever reads numbers from a file still reports bad ones with a `core.Diagnostic`.
- `@budget(max_heap_allocs: 0)` guards the lot in a private test wrapper.
- **To look at them:** every type prints as JSON, and `platform.ray_line` and `platform.aabb_lines` give `DebugLine`s.

## Consequences

- Clicking on something in the world is two calls, and right under split screen, roll and any lens.
- Random games replay in Loop-Tape and roll back, because the dice are in the state.
- Changing the generator, its seeding or `fork` breaks saves and tapes. The pinned test is there to make that a decision.
