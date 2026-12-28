# ADR 0019: Areas and Triggers

- **Date:** 2026-12-23
- **Status:** Accepted
- **Refines:** [ADR 0001](0001-three-ring-workspace-and-dependencies.md), [ADR 0012](0012-articulated-physics.md), [ADR 0018](0018-unified-time-timelines-and-feel.md)
- **Related:** [ADR 0020](0020-live-timeline-and-rolling-dvr.md) (Live Timeline Overlay & Rolling DVR)

## Context
Trigger volumes and overlap areas are a perennial source of subtle bugs in existing engines:
- **Ghost overlaps:** Disabling, despawning, or teleporting a collider mid-overlap silently drops `OnTriggerExit` (Unity) or leaves stale entries in manual tracking arrays (Godot).
- **Missing `Stay` / dwell tracking:** Engines that only emit enter/exit force every game to hand-roll tracking sets and per-occupant dwell timers—which then drift from local clocks and hitstop.
- **Bitmask blindness:** Mixing up collision *layer* ("what am I?") vs. *mask* ("what do I detect?") causes triggers to fail silently with zero diagnostics.
- **Physics-only tax:** Requiring a full physics rigidbody/sensor just to test a transient attack hitbox, pickup radius, or interaction zone couples pure Ring-0 simulation to Ring-2 physics.

Sausage solves these by defining **one deterministic, diff-based overlap model** across two clean tiers: pure Ring-0 geometric areas and Ring-2 Jolt physics sensors.

## Decision

### 1. One Unified Overlap Model (`Enter | Stay | Exit`)
Both geometric areas and physics sensors emit the exact same value-type `OverlapEvent` stream:

```blood
pub enum OverlapKind {
    Enter,
    Stay,
    Exit,
}

pub struct OverlapEvent {
    pub area: AreaId
    pub other: u64          // caller's entity/body/handle id
    pub kind: OverlapKind
    pub dwell: time.SimTime // time overlapped on the area's Clock (0 on Enter, total on Exit)
}
```

- **Diff-based lifecycle (guaranteed `Exit`):** Each tick, the solver computes the sorted set of `current_overlaps` and diffs it against `prev_overlaps`:
  - In `current` only → emit `Enter` (`dwell = 0`).
  - In both `prev` and `current` → advance `dwell` by the area's `Clock` step (`ADR 0018`) and emit `Stay`.
  - In `prev` only → emit `Exit` (with final `dwell`).
- **No ghost overlaps ever:** If an area is disabled (`active = false`), removed, teleported, or its occupant despawns or changes tags, that pair disappears from `current` and **guaranteedly emits `Exit` on that exact tick**.
- **Deterministic order:** Events are emitted in canonical `(area, other)` order so replay, rollback, and golden oracles never depend on hash-map iteration or broadphase thread order.

### 2. Two Complementary Tiers

#### Tier 1: Pure Geometric Areas (`packages/time` — Ring 0)
- Zero FFI, zero `needs`, zero Jolt required.
- Supports closed convex primitives: `Sphere`, `Capsule`, `Aabb`, and `Obb` (oriented box), positioned directly or attached to a `world.TransformGraph` node/socket.
- **Direct `Timeline` Window binding ([ADR 0018](0018-unified-time-timelines-and-feel.md)):** An area can be driven directly by a timeline window (`area.active = tl.in_window("active_hitbox")`). When the window closes—or the timeline is cancelled mid-swing—`active` flips to `false` and the diff cleanly emits `Exit` for every overlapping target on that tick.
- Ideal for hitboxes/hurtboxes, melee sweeps, pickup radii, interaction prompts, AI perception cones/radii, and pure `sim/` tests.

#### Tier 2: Physics Sensor Volumes (`packages/platform` + `packages/jolt` — Ring 1 / Ring 2)
- Extends `platform.BodyDesc` with `is_sensor: bool = false` (mapped to Jolt `BodyCreationSettings::mIsSensor = true`) and batched `Physics.capture_overlaps(mut out: [OverlapPair]) -> u32`.
- Sensors generate no physical contact impulses or restitution, participate in Jolt's broadphase/narrowphase against arbitrary dynamic/kinematic/articulated bodies, and feed their raw `(sensor_body, other_body)` pairs into the **exact same Ring-0 diff tracker** to produce `Enter | Stay { dwell } | Exit` events.
- Ideal for world-space triggers: goal/scoring zones, out-of-bounds volumes, hazard areas, camera zones, and articulated ragdoll overlap detection.

### 3. Named Tag Filters (Postel-Friendly, Zero Silent Bitmask Traps)
Instead of raw unnamed `u32` layer/mask integers where swapping `layer` and `mask` silently breaks detection:
- Games register named tags in a small `TagTable` (up to 64 tags, backed by a `u64` bitset at runtime—zero string comparisons on the hot path).
- Authoring APIs use explicit, unambiguous names:
  - `is_tags: ["hitbox", "projectile"]` (*what this volume is*)
  - `detects: ["hurtbox", "destructible"]` (*what this volume detects*)
- **Postel diagnostics:** Unknown tag names, empty `detects` on an active trigger, or non-finite/negative shape dimensions emit structured `core.Diagnostic` (`area.unknown_tag`, `area.empty_detects`, `area.invalid_shape`) with `did_you_mean` and `fix` hints.

### 4. Dual-Parity Authoring & Observability
- **Code & TOML parity:** Areas can be spawned in pure Blood code or declared in `.scene.toml` / `.bp.toml` (with `shape`, `is_tags`, `detects`, `clock`, and optional `timeline_window` binding).
- **Zero-allocation steady state:** Both `AreaSpace` (Ring 0) and the overlap differ reuse pre-allocated scratch buffers, verified with `@budget(max_heap_allocs: 0)` in private test wrappers.
- **Built-in debug overlay & inspection:**
  - `AreaSpace.inspect()` dumps active areas, shapes, tags, and current occupants + `dwell` as structured JSON/text.
  - Debug overlay draws wireframe primitives color-coded by state (dim = inactive window, cyan = armed/idle, amber = occupied, red = active combat/trigger edge) alongside occupant counts.
  - `Enter` and `Exit` edges stream into the Live Timeline Overlay ([ADR 0020](0020-live-timeline-and-rolling-dvr.md)).

## Checks
- Ring-0 unit tests in `packages/time`:
  - `Sphere`, `Capsule`, `Aabb`, and `Obb` overlap accuracy and boundary cases.
  - Guaranteed `Exit` on disable, removal, teleport, and tag change (zero ghost overlaps).
  - `dwell` advancing on the area's assigned `Clock` (pausing cleanly during `freeze_ticks` hitstop).
  - `Timeline` window driving `area.active` including mid-window cancel.
  - Postel `core.Diagnostic` for unknown tag names (`did_you_mean`), empty `detects`, and `NaN`/negative extents.
  - `@budget(max_heap_allocs: 0)` on `AreaSpace.step` and overlap diffing.
- Native integration test in `packages/jolt`:
  - `is_sensor: true` body produces overlap pairs with zero impulse on passing dynamic bodies, and survives `SaveState`/`RestoreState` ([ADR 0009](0009-physics-snapshots.md)).

## Limits
- **Closed convex primitives only for triggers.** Concave triangle meshes are deliberately unsupported as trigger volumes because inside/outside semantics are ambiguous and slow; complex zones compose multiple primitive shapes instead.
- **Swept / continuous trigger tunneling:** Fast-moving projectiles that cross a thin trigger in less than one tick should use `Physics.cast` (or swept segment tests) rather than point-in-time overlap alone.
