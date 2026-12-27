# ADR 0018: Unified Time, Clocks, Timelines, and Game Feel

- **Date:** 2026-12-23
- **Status:** Accepted
- **Refines:** [ADR 0001](0001-three-ring-workspace-and-dependencies.md), [ADR 0002](0002-hot-state-and-checkpoint-spine.md)
- **Related:** [ADR 0019](0019-areas-and-triggers.md) (Areas & Triggers), [ADR 0020](0020-live-timeline-and-rolling-dvr.md) (Live Timeline Overlay & Rolling DVR)
- **Amended by:** [ADR 0101](0101-hot-state-save-and-load.md) (`core.HotState` saves and loads the state, so a state no longer derives `bind.Pack`)

## Context
Traditional game engines split time across four incompatible, stateful subsystems: an animation player, a timer manager, a tween runner, and a global `timeScale` float. The moment a game introduces hitstop, local slow-motion, speed-scaled locomotion, interrupts, or deterministic replay, those clocks drift apart: animation events silently drop on blend-out, timers race animation lengths, global `timeScale = 0` freezes UI and input buffers, and orphaned tweens keep mutating state after an action is cancelled.

Sausage already has the right foundation to eliminate this class of bugs:
- `anim.Rig.sample(clip, time, mut out)` in `packages/anim` is stateless and owns no clock.
- `platform.Audio` deliberately avoids querying hardware playback clocks so simulation stays deterministic.
- `GameState` derives `core.HotState` ~~and `bind.Pack`~~ (not since [ADR 0101](0101-hot-state-save-and-load.md)), meaning all gameplay timing state must be plain, serializable, zero-allocation value data that survives hot-reload, rollback, and loop-tape replay without hidden callbacks or orphaned coroutines.

## Decision

### 1. Package Boundary: `packages/time` (Ring 0)
- **Ring 0** (`caps: []`, zero `needs`, zero FFI; depends only on `packages/core` and `packages/world`).
- Pure Blood game simulations (`sim/`) can use clocks, timelines, timers, temporal forgiveness, tweens, springs, curves, and trauma shake with zero engine service dependencies.
- All runtime state structs derive `Copy` (where fixed-size), `core.HotState`, ~~`bind.Pack`,~~ and `std.Json` (without `bind.Pack` since [ADR 0101](0101-hot-state-save-and-load.md)). Steady-state stepping is guarded by `@budget(max_heap_allocs: 0)` in private test wrappers.
- Optional TOML authoring helpers live in a Ring 1 companion or `packages/scene` / `packages/cook` boundary so `packages/time` itself stays strictly Ring 0 with no `toml` dependency.

### 2. Canonical Internal Time: `SimTime` (`36_000` Sub-Ticks / Second)
To avoid both `f32` accumulation drift and rigid modal locks ("seconds forbidden in a fixed-tick game"), Sausage separates **authoring units** from **internal representation**:

- **Internal type:** `SimTime(i64)` measured in exact **sub-ticks** at `SUBTICKS_PER_SEC = 36_000`:
  - `36_000` is the exact common multiple of every standard animation, simulation, and display rate:
    - `24 fps` (`anim.FPS`) = `1_500` sub-ticks
    - `30 Hz` = `1_200` | `60 Hz` = `600` | `120 Hz` = `300` | `144 Hz` = `250` | `240 Hz` = `150`
    - `1 ms` = `36` sub-ticks
  - Consequently, `9f` at `60 Hz` (`5_400`) and `0.15s` (`5_400`) are bit-for-bit identical.
  - `i64` spans ±8 million years at `36_000/s` with zero floating-point drift across arbitrarily long sessions and deterministic cross-platform replays.
- **Postel authoring (`Duration`):**
  - Code: `Duration.ticks(9, hz)` / `Duration.secs(0.15)` / `Duration.ms(150)`.
  - TOML: accepts `"9f"` / `"9t"` (ticks at configured `tick_hz`), `"0.15s"`, `"150ms"`, or numeric seconds; rejects `NaN`, negative durations where disallowed, or unknown suffixes with a structured `core.Diagnostic` (`time.bad_duration`, `did_you_mean`, `fix`).
- **Conversion at boundaries:** `SimTime.to_secs() -> f32` is computed only on read (e.g. when calling `anim.Rig.sample` or evaluating a curve), never accumulated back into state.

### 3. Hierarchical Clocks (`ClockTree`)
Instead of a single global `timeScale`, `GameState` owns a compact, fixed-capacity `ClockTree`:

```text
Clock.REAL  (unscaled sim tick — UI, pause menus, input sampling, hitstop countdowns)
  └── Clock.WORLD  (gameplay sim — pause, global slow-mo, global hitstop)
        ├── Clock.GROUP(id)  (team, zone, or category dilation)
        └── Clock.LOCAL(id)  (per-actor hitstop or haste without freezing the world)
```

- **Effective step:** Each clock computes `dt = parent.dt * scale` (in integer fixed-point or clamped finite `f32` converted to `SimTime`), or `SimTime(0)` when `paused` or `freeze_ticks > 0`.
- **First-class Hitstop:** `clocks.freeze(clock, ticks)` decrements `freeze_ticks` on **parent-clock ticks** (or `REAL` ticks). A frozen clock yields `dt = 0` and `frozen = true` cleanly—no `0.01` dilation hack is ever needed.
- **Smooth Dilation Ramps:** `clocks.dilate(clock, curve, duration)` modulates a clock's scale over a curve (e.g. drop to `0.0` for impact, ease back to `1.0` over `0.15s`) driven by its parent clock.
- **Postel safety:** `scale` is clamped to finite non-negative values (`NaN` / negative scales are rejected with `time.invalid_scale` diagnostic and never propagate).

### 4. One Unified `Timeline` (Animation + Curves + Windows + Cues)
A `Timeline` replaces separate animation clocks, gameplay sequencing timers, and chained tweens with **one authoritative playhead (`SimTime`)** advanced by a single `ClockId`:

- **Track types on a single `Timeline`:**
  1. **Pose track:** Names an `anim.Rig` clip (plus optional blend-in/blend-out and speed multiplier); gameplay calls `anim.Rig.sample(rig, clip, playhead.to_secs(), mut pose)` directly—zero clock drift between logic and visuals.
  2. **Curve / Tween track:** Keyframed or eased `f32`, `V2`, `V3`, `Quat`, or `Color` channels sampled at `playhead`.
  3. **Window (Span) track:** Named half-open intervals `[start..end)` (e.g. `"startup"`, `"active_hitbox"`, `"invuln"`, `"cancel_window"`, `"trail_on"`). Supports:
     - Instant state query: `tl.in_window("active_hitbox") -> bool` and normalized progress `tl.window_progress("active_hitbox") -> f32`.
     - Explicit edge emission: `WindowEnter(name)` / `WindowExit(name)`.
     - **Cancel safety:** Cancelling or interrupting a `Timeline` mid-play **always** emits `WindowExit` for every currently active window on that tick, preventing stuck hitboxes, stuck invulnerability, or orphaned effects.
  4. **Cue (Point) track:** One-shot markers at exact `SimTime` offsets (`"footstep"`, `"release"`, `"impact"`), emitted as **returned value records** (`TimelineEvent`) on the tick the playhead crosses `t`—never magic string reflection callbacks.
- **Dual-parity authoring:** Construct a `TimelineDef` directly in Blood code (fluent builder, zero TOML required) or load from `.timeline.toml` (hot-reloadable at Tier 0 during `sausage loop`).
- **Looping & speed scaling:** Scaling a `Timeline`'s clock (`0.5x`, `1.5x`), freezing it for hitstop, or scrubbing it backward in Loop-Tape keeps all four tracks 100% locked together.

### 5. Value-Type Timers & Temporal Forgiveness
Small ~~`@derive(Copy, HotState, bind.Pack)`~~ `@derive(Copy, HotState)` structs embedded directly inside actor/game structs so their lifetimes match their owner automatically (zero heap allocation, zero orphan leaks):
- **`Timer` / `Cooldown`:** One-shot or repeating countdown ticked by `ClockStep`; returns `fired: bool` (or `fires: u32`) and normalized `progress() -> f32`.
- **`Coyote` (Grace Window):** Records `mark_true()` while a condition holds (e.g. grounded) and answers `active()` for `window: SimTime` after it becomes false.
- **`InputBuffer`:** Records `press()` with a `window: SimTime`, answers `pending()`, and atomically clears via `consume() -> bool` when the action becomes legal.
- **`HoldTimer`:** Tracks continuous hold duration toward a threshold (`progress() -> f32`, `reached() -> bool`) for charge actions and hold-to-confirm inputs.

### 6. Standalone `TweenPool` (Procedural One-Shots)
For fire-and-forget procedural motion (UI popups, damage flashes, camera FOV punches, transient VFX scales) where declaring a full `Timeline` on an entity is overkill:
- Pre-allocated `world.Pool<Tween>` (`@budget(max_heap_allocs: 0)` steady state).
- Each tween binds to a `ClockId`, an optional `owner: u64` tag (so `tweens.cancel_owner(id)` cleanly kills all transient tweens when an actor is interrupted or despawned), an `Ease` or `Curve`, and optional sequential chaining.

### 7. Procedural Game Feel Primitives (Pure Ring-0 Math)
- **Analytic Damped Springs (`Spring`, `SpringV3`, `SpringQuat`):** Parameterized by human-friendly **frequency (`hz`)** and **damping ratio (`zeta`: `< 1.0` bouncy, `1.0` critically damped, `> 1.0` overdamped)**. Solved in closed form (exact exponential decay/oscillation), unconditionally stable at any `dt` without sub-stepping or explosion.
- **Easings & Piecewise Curves (`Ease`, `Curve`):** Standard easing families (`Linear`, `Quad`/`Cubic`/`Quart`/`Expo`/`Back`/`Elastic`/`Bounce` × `In`/`Out`/`InOut`) plus keyframed cubic Hermite `Curve` shared across `Timeline`, `TweenPool`, `ClockTree` dilation, and audio/UI fades.
- **Trauma & Deterministic Shake (`Trauma`):** Scalar `0.0..1.0` with linear decay per `ClockStep`, evaluated as `trauma²` (or `trauma³`) × deterministic seeded noise—driving 2D/3D camera offset/roll, UI punch, or controller rumble with zero RNG drift across replays.

### 8. Built-In Observability
- `ClockTree.inspect()`, `Timeline.inspect()`, and `TweenPool.inspect()` emit structured JSON/text snapshots (active clocks, effective scales, remaining `freeze_ticks`, active playheads, open windows, and fired cues).
- Every tick's `TimelineEvent`s and clock state transitions feed directly into the dev-only Live Timeline Overlay and Rolling DVR ([ADR 0020](0020-live-timeline-and-rolling-dvr.md)).

## Checks
- `packages/time` unit tests verifying:
  - `SimTime` exactness across `24/30/60/120/144/240 Hz` and `ms` conversions, with zero drift over 100,000 ticks.
  - `ClockTree` parent/child dilation, discrete `freeze_ticks` hitstop, and `NaN`/negative scale rejection with `core.Diagnostic`.
  - `Timeline` lockstep pose/curve/window/cue evaluation across speed scaling, hitstop freeze, looping, and mid-window cancellation (guaranteed `WindowExit`).
  - `Coyote`, `InputBuffer`, `HoldTimer`, `TweenPool` owner-cancellation, analytic `Spring` stability at extreme `dt`, and deterministic `Trauma` replay.
  - `@budget(max_heap_allocs: 0)` on `ClockTree.step`, `Timeline.step`, `TweenPool.step`, and `Spring.step`.
  - `HotState` ~~+ `bind.Pack`~~ round-trip fidelity for all time structs.

## Limits
- **Not a coroutine/script scheduler.** Long-running narrative/cutscene scripts with arbitrary control flow belong in `packages/script` (PsychoScript), which can still await `Clock` ticks and `Timeline` cues.
- **Physics stepping remains world-clocked.** Jolt (`packages/jolt`) advances on a single world step per tick; per-actor `Clock.LOCAL` hitstop freezes an actor's `Timeline`, timers, and kinematic/muscle drives while optional velocity freeze/restore is applied explicitly by the game or physics controller.
