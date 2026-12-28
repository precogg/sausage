# ADR 0025: Camera Rig (Cinemachine-Lite)

- **Date:** 2026-12-23
- **Status:** Accepted
- **Builds on:** [ADR 0002](0002-hot-state-and-checkpoint-spine.md), [ADR 0007](0007-gpu-and-render-as-built.md), [ADR 0014](0014-game-options.md), [ADR 0018](0018-unified-time-timelines-and-feel.md), [ADR 0019](0019-areas-and-triggers.md), [ADR 0023](0023-haptics-and-effect-bundles.md)
- **Amended by:** [ADR 0101](0101-hot-state-save-and-load.md) (the engine's types save with `core.HotState` and no longer derive `bind.Pack`)

## Context

`packages/platform` already exposes `platform.Camera`, `platform.Viewport`, `platform.Camera.ears`, and `platform.DebugLine`, and `packages/render` supports multi-viewport `render_frame` and offscreen `render_to` ([ADR 0007](0007-gpu-and-render-as-built.md)). Without a first-class camera rig, every game re-invents framerate-dependent lerp hacks (`lerp(a, b, 0.1)`), brittle transition timers, ad-hoc multi-target framing, and uncoordinated screen shake.

At the same time, mature camera systems reveal clear failure modes to avoid:
- **Execution-order jitter** (`Update` vs `FixedUpdate` vs `LateUpdate` fighting physics) and non-deterministic hidden state that breaks replay/rewind.
- **Ghost camera zones** when an entity teleports or a trigger disables mid-overlap.
- **Abrupt zoom oscillation** when framing multiple targets in local multiplayer.
- **Uninspectable camera math** where framing feels "off" and developers cannot visualize frustums, deadzones, or confiner clamping.

## Decision

Introduce a Ring 1 **`packages/camera`** package (`zero allow_ffi`, depends on `core`, `world`, `time`, `platform`, `toml`) implementing a deterministic, Cinemachine-lite **Virtual Camera + Priority/Blend + TargetGroup + Post-Blend Modifier** rig, plus one small default-compatible `roll_deg` addition to `platform.Camera`.

### 1. Package Placement and Capability Boundary

- `packages/camera` lives in **Ring 1** so it directly outputs `platform.Camera`, `platform.Viewport`, `platform.Listener`, and `platform.DebugLine`, and owns dual-parity `.cam.toml` parsing with structured `core.Diagnostic`s.
- **Pure core stepping:** `CameraRig.step(...)`, `CameraRig.sample(alpha)`, and `TargetGroup.frame(...)` have `caps: []` and zero `needs`—100% pure, deterministic, and unit-testable without a window or physics world.
- **Opt-in batched occlusion:** Only the optional SpringArm occlusion helper `CameraRig.resolve_occlusion(...)` declares `needs { platform.Physics }` and submits a single batched `Physics.cast` (`Shape.sphere(probe_radius)`) per rig.

### 2. Minimal Addition to `platform.Camera` and `packages/render`

Add a default-compatible roll field to `platform.Camera` (`packages/platform/src/types.blood`):

```blood
pub struct Camera {
    pub eye_x: f32 = 0.0f32
    pub eye_y: f32 = 0.0f32
    pub eye_z: f32 = 0.0f32
    pub target_x: f32 = 0.0f32
    pub target_y: f32 = 0.0f32
    pub target_z: f32 = 0.0f32
    pub fov_deg: f32 = 52.0f32
    pub roll_deg: f32 = 0.0f32
}
```

`packages/render/src/view.blood` (`look_from`) rotates the view basis around the forward axis by `roll_deg` (zero cost when `0.0`), enabling Dutch tilts and rotational trauma shake without adding clip-plane boilerplate.

### 3. Four-Stage Deterministic Pipeline

Each `CameraRig` maps **1 rig → 1 `CameraPose`** and runs an explicit 4-stage pipeline on fixed `time.SimTime` ticks:

1. **Virtual Camera Resolution & Blending (`VirtualCamera` + `BlendState`):**
   - `VirtualCamera` (`VcamId = world.Handle<VirtualCamera>`) lives in a fixed-capacity `world.Pool<VirtualCamera>`:
     - `priority: i32`, `enabled: bool`, `clock: time.ClockId` (default `Clock.WORLD`; cutscenes/menus use `Clock.REAL`).
     - `follow: FollowMode` (`Fixed(V3)` | `Point` | `TargetGroup` | `Orbit { yaw, pitch, dist }`) + `follow_offset: V3` + `follow_spring: SpringSpec { hz, zeta }`.
     - `aim: AimMode` (`Fixed(V3)` | `LookAt` | `LookAtGroup` | `MatchFollowForward`) + `aim_offset: V3` + `aim_spring: SpringSpec`.
     - `deadzone: Deadzone` (normalized screen-space `half_w`, `half_h` and soft-zone `soft_w`, `soft_h`).
     - `lookahead: Lookahead` (`time_secs`, `max_dist`, `smooth_hz` leading target velocity smoothly).
     - `framing: GroupFraming` (`pad_m`, `min_dist`, `max_dist`, `zoom_in_hz`, `zoom_out_hz` — **asymmetric hysteresis** so zoom-out is snappy on separation while zoom-in eases back calmly).
     - `lens: Lens { fov_deg, roll_deg }`.
     - `confiner: Confiner` (`None` | `Aabb { min, max }` | `PlaneBounds`).
     - `blend_in: BlendSpec { duration: time.SimTime, ease: time.Ease }` (`duration == 0` is a hard cut).
   - Highest `priority` among `enabled` vcams wins (deterministic tie-break by `VcamId`). On winner change, `CameraRig` captures the outgoing pose and blends across `blend_in` using `time.Ease` / `time.Curve`.
   - **Camera Zones ([ADR 0019](0019-areas-and-triggers.md)):** `CameraZone` maps an `AreaId` → `VcamId` (with optional `priority_boost`). Feeding diff-based `OverlapEvent`s (`Enter` enables, `Exit` disables) guarantees a zone can never stick on teleport or entity removal.

2. **Multi-Target Framing (`TargetGroup`):**
   - Fixed-capacity array of up to `8` targets (`{ id: u64, pos: V3, vel: V3, weight: f32, radius: f32 }`) for 1–4 local seats plus focal world objects.
   - Computes weighted centroid and projected bounding extents against `fov_deg` and viewport `aspect`, solving required distance clamped to `[min_dist, max_dist]` through asymmetric `zoom_out_hz` / `zoom_in_hz` analytic `time.Spring`s.

3. **Post-Blend Modifier Stack:**
   - Applied *after* vcam blending so impacts survive mid-transition cleanly:
     - **Trauma Shake:** Embeds `time.Trauma` ([ADR 0018](0018-unified-time-timelines-and-feel.md)), producing deterministic seeded offset/roll scaled by `trauma² × options.screen_shake` ([ADR 0014](0014-game-options.md)), coordinated directly by `fx.EffectDef` ([ADR 0023](0023-haptics-and-effect-bundles.md)).
     - **Directional Kick / Impulse:** `rig.kick(dir: V3, strength: f32, fov_punch: f32)` drives a dedicated `time.SpringV3` + `time.Spring` for recoil, landings, and blasts.
     - **SpringArm Occlusion (opt-in):** Batched `Physics.cast` from `target → eye` pulls `eye` inward instantaneously on hit and springs back smoothly once clear.

4. **Canonical Pose Output & Render Interpolation:**
   - Guards finite values, `|eye - target| >= 1e-3`, and `fov_deg in [10..150]` so `render.usable()` never silently drops a viewport.
   - Stores `prev_pose`, `curr_pose`, and `cut_this_tick: bool`. Rendering calls `rig.sample(alpha) -> platform.Camera` for smooth high-Hz output (120/144/240 Hz) over a fixed sim tick; `cut_this_tick` suppresses interpolation across hard cuts.

### 4. Split-Screen Composition (`camera.SplitLayout`)

Because each `CameraRig` outputs a single `CameraPose`, multi-camera views (2–4 player split-screen, picture-in-picture, offscreen replay cams) compose cleanly via a thin `camera.SplitLayout` helper mapping `1..4` rigs + layout mode (`Single | SplitH | SplitV | Quad`) into `[platform.Viewport]` and `[platform.Listener]` (via `platform.Camera.ears`).

### 5. Hot-Reload, Determinism, Dual-Parity Authoring & Zero-Alloc Budget

- `CameraRig`, `VirtualCamera`, `TargetGroup`, and `BlendState` derive `core.HotState`, ~~`bind.Pack`,~~ and `std.Json` (without `bind.Pack` since [ADR 0101](0101-hot-state-save-and-load.md)) so games can embed `CameraRig` directly inside `GameState`—making every cut, blend, and shake bit-identical across Loop-Tape ([ADR 0010](0010-record-and-loop.md)) and Rolling DVR ([ADR 0020](0020-live-timeline-and-rolling-dvr.md)).
- **Dual-parity authoring:** `VirtualCamera` structs map 1:1 to hot-reloadable `.cam.toml` files (Postel shorthand: `blend_in = "200ms"`, `spring = 5.0` → critically damped `zeta = 1.0`, `dist = [12, 32]`; invalid FOV, inverted bounds, `hz <= 0`, or `NaN` emit structured `core.Diagnostic` with `did_you_mean` and `fix`).
- **Zero-allocation steady state:** Fixed-capacity pools and stack scratch buffers; `CameraRig.step`, `CameraRig.sample`, `TargetGroup.frame`, and `emit_debug_lines` are guarded by `@budget(max_heap_allocs: 0)` in private test wrappers.

### 6. Built-In Observability

- `CameraRig.view()` returns a `@derive(std.Json)` snapshot (`active_vcam`, `priority`, `blend_from`, `blend_progress`, `pose`, `target_group_centroid`, `target_group_radius`, `trauma`, `kick_mag`, `confiner_clamped`, `occluded`) surfaced in `.sausage/dev/state.json`.
- `CameraRig.emit_debug_lines(mut out: [platform.DebugLine], flags)` draws active/blending/standby vcam frustums, TargetGroup bounds + centroid, confiner AABB (flashing red when clamping), lookahead vector, and SpringArm occlusion ray/hit.

## Consequences

- Games get declarative, deterministic, Cinemachine-grade framing and transitions without per-game lerp hacks or execution-order bugs.
- Every camera cut, blend, and trauma kick is reproducible in headless tests, Loop-Tape, and Rolling DVR.
- `packages/platform` gains one backwards-compatible field (`Camera.roll_deg = 0.0`), and `packages/render` updates `look_from` to honor it.
