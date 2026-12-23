# ADR 0023: Haptics and Unified Effect Bundles

- **Date:** 2026-12-23
- **Status:** Accepted
- **Builds on:** [ADR 0014](0014-game-options.md), [ADR 0017](0017-asset-files.md), [ADR 0018](0018-unified-time-timelines-and-feel.md), [ADR 0021](0021-sound-cues-and-synth.md), [ADR 0022](0022-vfx-particles-trails-decals.md)

## Context

VFX ([ADR 0022](0022-vfx-particles-trails-decals.md)), SFX ([ADR 0021](0021-sound-cues-and-synth.md)), controller rumble, camera shake (`time.Trauma`), and hitstop (`time.ClockTree`) are frequently authored and tuned together as a single "moment" (an impact, a dash, a landing, a UI confirm)—yet developers also need to trigger any one of them independently without paying a heavy framework tax (Unreal's GAS boilerplate) or losing determinism and local-multiplayer seat awareness (Unity's `MMFeedbacks`).

Meanwhile, controller rumble is missing from `platform` and `sdl3`, and naive rumble calls (`rumble(1.0, 1.0)`) quickly break down when multiple systems fire concurrently, when local multiplayer seats share a screen, or when Bluetooth controllers are spammed with per-frame HID packets.

## Decision

1. Add a minimal **`platform.Haptics`** service (Ring 1 contract, Ring 2 `sdl3.Haptics` backend, plus `HapticsProbe` for headless tests).
2. Introduce a Ring 1 **`packages/fx`** package (`zero allow_ffi`, depends on `core`, `world`, `time`, `platform`, `sfx`, `vfx`) containing:
   - **`fx.HapticsMixer`** — a budgeted, priority-ducking, 4-seat rumble mixer.
   - **`fx.EffectDef` & `fx.Player`** — an optional, hot-reloadable bundler (`.fx.toml` ↔ Blood struct) that coordinates VFX + SFX + Haptics + `time.Trauma` + `time.ClockTree` hitstop on one `SimTime` timeline.

### 1. Hardware Contract: `platform.Haptics`

Minimal, batched, seat-addressed Ring 1 service in `packages/platform`:

```blood
@repr(C)
@derive(Copy, Eq, std.Json)
pub struct RumbleState {
    pub low: f32 = 0.0f32      // heavy / low-frequency motor [0..1]
    pub high: f32 = 0.0f32     // light / high-frequency motor [0..1]
    pub trig_l: f32 = 0.0f32   // left impulse trigger [0..1] (ignored if unsupported)
    pub trig_r: f32 = 0.0f32   // right impulse trigger [0..1]
}

pub service Haptics {
    /// Sets target motor outputs for up to 4 local seats. Values are clamped to [0..1]; NaN is refused.
    fn set_rumble(seats: [RumbleState; 4])
}
```

- **Ring 2 (`packages/sdl3`):** Translates each seat's `RumbleState` to `SDL_RumbleGamepad` and `SDL_RumbleGamepadTriggers` (using a short safety duration, e.g., `150ms`, refreshed as long as active so a crash or pause never leaves a controller stuck vibrating). Seats using keyboard+mouse are automatically silenced. Future DualSense enhanced trigger/voice-coil translation lives strictly behind this HAL without changing Ring 1 code.
- **Headless / Tests (`platform.HapticsProbe`):** Records per-tick `[RumbleState; 4]` history and refused `NaN` counts so tests and `sausage loop` can assert exact tactile feedback without hardware.

### 2. Budgeted 4-Seat Haptics Mixer (`fx.HapticsMixer`)

Treats rumble like a 4-seat audio mixer instead of last-write-wins:

- **Rumble clips (`fx.RumbleDef`):** Dual-parity struct/TOML defining `duration` (`SimTime`), `priority` (`Ui` > `Impact` > `Loop`), and `time.Curve` envelopes for `low`, `high`, `trig_l`, `trig_r` (with Postel shorthand: `low = 0.6` expands to a flat/fade-out envelope).
- **Per-seat voice cap:** Fixed pool of up to `8` active clips per seat (`@budget(max_heap_allocs: 0)`). When full, steals lowest-priority quietest clip.
- **Priority ducking (anti-mud mixing):**
  - Within a priority tier, channels combine via **weighted max** (not blind sum, which saturates motors into a flat buzz).
  - Higher-priority transients (`Ui`, `Impact`) **duck** active `Loop` rumble by `1.0 - duck_factor` (default `0.75`) so a punchy hit still reads crisply over a continuous rumble loop.
- **Seat routing:**
  - Explicit `SeatMask` (e.g., the player who dashed or took damage), OR
  - Spatial routing from a world position to each seat's listener/actor with `near`/`far` distance falloff (great for shared-screen explosions).
- **Packet throttling & hysteresis:** Dispatches to `platform.Haptics.set_rumble` at a capped rate (e.g., every `16ms`–`20ms`) and skips redundant HID writes when per-motor delta is `< 0.03` (except transitions to/from exact `0.0`, which always flush immediately so rumble stops crisply).
- **Options integration ([ADR 0014](0014-game-options.md)):** Multiplies every seat's final output by `options.rumble_strength` (global and/or per-seat `0..100%`), with `0%` short-circuiting all hardware writes.

### 3. Optional Unified Effect Bundles (`fx.EffectDef` / `*.fx.toml`)

VFX, SFX, and Haptics are always directly callable on their own (`vfx.spawn`, `sfx.play`, `haptics.pulse`)—zero mandatory wrapper. When you *do* want them bundled as "two peas in a pod," author an `EffectDef`:

```toml
# assets/fx/heavy_impact.fx.toml
clock = "world"

[[entries]]
at = "0f"
kind = "vfx"
asset = "vfx/hit_sparks.vfx.toml"
scale_by = "intensity"        # maps shared param "intensity" -> burst/size scale

[[entries]]
at = "0f"
kind = "sfx"
asset = "sfx/impact_heavy.sfx.toml"
# inherits shared params ("intensity", "surface") automatically

[[entries]]
at = "0f"
kind = "rumble"
priority = "impact"
duration = "140ms"
low = { start = 0.9, end = 0.0, ease = "ease_out" }
high = { start = 0.5, end = 0.0, ease = "ease_out" }
scale_by = "intensity"

[[entries]]
at = "0f"
kind = "trauma"               # feeds time.Trauma (ADR 0018)
amount = 0.45
scale_by = "intensity"

[[entries]]
at = "1f"
kind = "decal"
asset = "vfx/scorch_mark.vfx.toml"

[[entries]]
at = "0f"
kind = "hitstop"              # optional discrete freeze_ticks on target clock
ticks = 3
clock = "world"
```

#### One-Shot & Continuous (`Timeline`) Integration
- **One-shot:** `fx.play(HEAVY_IMPACT, FxContext { pos, normal, surface: "metal", intensity: 0.85, seats: SeatMask.seat(0) })` schedules all entries on `SimTime` offsets using a zero-alloc `EffectPool`, fanning out `pos`, `normal`, `surface`, `intensity`, `scale`, and `seats` to every sub-system.
- **Continuous / Looping (`fx.ActiveEffect`):** Driving a looping bundle (e.g., a charge-up, sprint, or beam) returns an `EffectHandle`. Updating `fx.set_transform(handle, pos, rot)` and `fx.set_param(handle, "charge", 0.6)` updates its attached particle emitter, ribbon trail, looping SFX voice, and continuous rumble loop in lockstep. Calling `fx.stop(handle)` cleanly detaches trails, stops emitter spawning, fades out the sound, and releases the rumble loop.
- **Direct `time.Timeline` ([ADR 0018](0018-unified-time-timelines-and-feel.md)) binding:**
  - `Timeline` `Cue` edges fire one-shot `EffectDef`s at exact animation frames/times.
  - `Timeline` `Window` spans start a continuous `EffectDef` on window entry and automatically call `fx.stop(handle)` on window exit or cancel—eliminating orphaned trails, stuck loops, and stuck rumble forever.

### 4. Accessibility, Budgeting, and Postel's Law

- `options.reduce_flashes` suppresses flash entries; `options.screen_shake` scales `trauma` entries; `options.rumble_strength` scales `rumble` entries; `options.vfx_density` scales `vfx` entries—all centrally honored by `fx.Player` without per-callsite checks in game code.
- `fx.Player` owns fixed pools (`max_active_effects`, `max_pending_entries`) with `@budget(max_heap_allocs: 0)` in steady state.
- Authoring diagnostics follow Postel's Law: missing sub-asset, unknown entry `kind`, invalid `at` duration, or `NaN` parameters emit structured `core.Diagnostic` with `did_you_mean` and `fix` while keeping the rest of the bundle functional in `sausage dev`.

### 5. Observability & `sausage dev` Rewind

- `.sausage/dev/state.json` includes `fx` (active one-shots/loops, pending delayed entries, budget drops) and `haptics` (per-seat `[low, high, trig_l, trig_r]` and active clip counts), right beside `audio` and `vfx`.
- On `sausage dev` reload, `.fx.toml` hot-reloads in place ([ADR 0017](0017-asset-files.md)).
- On `sausage loop` reset, trap recovery, or [ADR 0020](0020-live-timeline-and-rolling-dvr.md) DVR pause/scrub, `fx.Player` clears transient schedules and `fx.HapticsMixer` immediately flushes `[RumbleState {}; 4]` so controllers never vibrate while paused or scrubbing history.

## Consequences

- Games get Unity `Feel`-level rapid iteration and Unreal `GameplayCue`-level decoupling (surface switches, shared parameters, hot-reloadable bundles) with zero framework lock-in, full determinism, and native 4-seat multiplayer support.
- Every subsystem (`sfx`, `vfx`, `haptics`, `time`) remains independently usable and testable in isolation.
- Bundling VFX + SFX + Haptics + Trauma + Hitstop onto `time.SimTime` and `time.Timeline` closes the loop on Sausage's cohesive time-and-feel architecture.

## As built: `packages/fx`

`packages/fx` is there; the `sdl3` backend for `platform.Haptics` is not part of it. Where the text above left a choice:

- **A tick:** `clocks.step`, `player.step(stage, clocks)`, and then the tick's plays. `Stage` holds the `vfx.World`, the `sfx.Bank`, the `HapticsMixer` and a `time.Trauma` for each seat. Each works alone too, and `Player.step` steps them all.
- **Assets** are added through the player (`add_vfx`, `add_cue`) under the names that effects have for them. So it knows which parameters a cue reads, and what would never end by itself. `play` ends that with the bundle.
- **`scale_by`** takes `intensity`, `scale`, or a name the bundle declares (`params = { charge = 0.0 }`), so that a wrong name is found when the file is read.
- **No named seats** in the `FxContext` means that whoever has a listener near enough feels it. Trauma goes the same way.
- **Rumble and trauma run in real time**, so that a hitstop is felt. While the world is paused, both hold still, and only `Ui` rumble is felt. `silence_all` ends all rumble at once.
- **A bare strength** (`low = 0.6`) fades out, and in a `Loop` it stays.
- **A level rumble is written again every 100 ms**, because a backend may let a motor stop by itself after 150 ms.
- **Pending entries have no pool of their own.** Each active effect has room for all of its entries (at most 32), so `Limits.active` is the only budget. When it is full, a finished `play` gives way first, and what was started never does.
- **An emitter cannot change its size.** One that gives off steadily is followed by another when `set_param` takes it a tenth away. One with a burst keeps the size it began with.
- **A changed file** begins again what was started, under its old handle, but without its trauma, hitstop and decals.
- **`flash = true`** on a `vfx` entry marks what `reduce_flashes` leaves out.

### Open
- `Player.view` and `HapticsMixer.view` are not in `.sausage/dev/state.json` yet.
- A game keeps its `Player` and `Stage` in its show, and calls `Player.clear` in `on_rewind`: [ADR 0043](0043-show-and-data-assets.md).
- `.fx.toml` is an asset since [ADR 0043](0043-show-and-data-assets.md). The game gives its text to `Player.add_file` in `on_reload`.
