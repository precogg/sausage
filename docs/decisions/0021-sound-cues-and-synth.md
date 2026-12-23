# ADR 0021: Sound Cues, Mix Snapshots, and Procedural Synth

- **Date:** 2026-12-23
- **Status:** Accepted
- **Builds on:** [ADR 0014](0014-game-options.md), [ADR 0016](0016-audio-as-built.md), [ADR 0017](0017-asset-files.md), [ADR 0018](0018-unified-time-timelines-and-feel.md)

## Context

[ADR 0016](0016-audio-as-built.md) delivered a lock-free, 64-voice, 48 kHz stereo mixer (`packages/audio`) behind `platform.Audio` with 5 buses, priority voice stealing, anti-click ramps, 4-listener spatialization, offline rendering, deterministic rewind snapshots, and `load_samples(samples, channels, rate)`.

Raw `platform.Audio.play(AudioCue)` is the right low-level contract, but games quickly run into higher-level audio needs:

1. **Repetition fatigue & stacking:** Playing one WAV on every footstep or collision sounds robotic ("machine-gun effect") and piles up voices when 10 collisions happen on the same tick.
2. **Surface & parameter reactivity ("FMOD-light"):** Games want a single logical cue (e.g., `footstep`, `impact`, `engine_loop`) to pick variants by surface tag (`grass`, `metal`, `wood`), jitter pitch/gain, layer transient + body + tail, and map continuous game parameters (`intensity`, `speed`) to pitch, gain, and layer crossfades—without adopting external middleware (`.fspro` merge conflicts, bank loading bugs, plugin breakage) or wiring 15 nodes for a simple randomizer.
3. **Mix snapshots:** Pause menus, hit-confirm slow-mo, or underwater states need smooth bus ducking and muffling without hand-coding per-frame fade state machines.
4. **Procedural sounds:** Prototyping and stylized/arcade games benefit massively from parameter-driven synth sounds (`sfxr`/`bfxr`-style oscillators, noise, envelopes, filters) with tiny footprints and instant variation—without risking real-time DSP complexity or allocations on the audio thread.

## Decision

Introduce a Ring 1 **`packages/sfx`** package (`zero allow_ffi`, depends on `core`, `time`, `platform`) plus one minimal, lock-free filter hook on `platform.Audio` / `audio.Mixer`.

### 1. Sound Cues (`sfx.CueDef` / `*.sfx.toml`)

A `CueDef` is a dual-parity authoring unit (typed Blood struct ↔ hot-reloadable `.sfx.toml` asset via [ADR 0017](0017-asset-files.md)) that wraps one or more sounds with the containers games use 95% of the time:

```toml
# assets/sfx/impact_heavy.sfx.toml
bus = "sfx"
priority = 80
cooldown = "40ms"          # Postel Duration (ADR 0018); refuses re-trigger within window
max_polyphony = 3          # per-cue cap; steals oldest/quietest of this cue
steal = "quietest"         # oldest | quietest | reject
pitch = [0.92, 1.08]       # deterministic seeded jitter range
gain = [0.85, 1.0]
spatial = { near = 4.0, far = 32.0 }

[root]
kind = "layer"             # single | shuffle | layer | switch | sequence

[[root.layers]]
kind = "shuffle"           # shuffle-bag: never plays the same clip twice in a row
clips = ["sfx/thud_01.ogg", "sfx/thud_02.ogg", "sfx/thud_03.ogg"]

[[root.layers]]
kind = "switch"
param = "surface"
default = "stone"
[root.layers.cases]
metal = "sfx/clang_synth.synth.toml"
wood  = { kind = "shuffle", clips = ["sfx/wood_a.ogg", "sfx/wood_b.ogg"] }
stone = "sfx/gravel_crisp.ogg"
```

- **Built-in containers:**
  - `Single`: one `SoundId` (WAV, OGG, or baked `.synth.toml`).
  - `Shuffle`: Fisher-Yates shuffle bag (never repeats back-to-back until the bag exhausts; deterministic PRNG seeded from simulation state).
  - `Layer`: fires multiple children together, each with optional per-layer gain/pitch offset and delay (`SimTime`).
  - `Switch`: branches on a tag/string parameter (e.g., `surface = "metal"`) with an explicit `default` fallback and a `sfx.unknown_switch` diagnostic (with `did_you_mean`) when a bad tag is passed in dev.
  - `Sequence`: steps through children in order (useful for combo chains, escalating chimes), optionally resetting after an idle `Duration`.
- **Per-cue budgeting:** `cooldown` (in `time.SimTime`) and `max_polyphony` prevent event storms before they ever consume mixer voices. Drops and steals are counted for observability.
- **Deterministic PRNG:** Shuffle bags and pitch/gain jitter draw from a per-bank deterministic RNG seeded by tick/handle so `sausage loop` and replays (`ADR 0010`) emit identical `HeardCue` sequences.

### 2. "FMOD-light" Parameters (RTPC) and Mix Snapshots

- **Parameters (`sfx.ParamMap`):** A lightweight fixed-capacity table of `(param_id, f32)` bindings (e.g., `intensity`, `speed`, `combo`). Any `CueDef` or layer can bind a parameter through a `time.Curve` (ADR 0018) to modulate:
  - `gain` (including smooth crossfading between layers, e.g., low-speed vs high-speed loop),
  - `pitch` (e.g., rising pitch with combo count or engine RPM),
  - `delay` / `layer_enable` thresholds.
- **Running handles (`sfx.PlayHandle`):** Playing a looping or continuous cue returns a generational handle. Calling `bank.set_param(handle, "speed", 0.7)` batches `platform.VoiceChange` updates into `platform.Audio.adjust(...)` once per tick.
- **Mix Snapshots (`sfx.Snapshot`):** Named, stackable bus-mix overrides (e.g., `pause`, `hit_slowmo`, `underwater`) with `fade_in` and `fade_out` `Duration`s:
  - Smoothly ducks or boosts any of the 5 buses (`Master`, `Sfx`, `Ambience`, `Music`, `Voice`), multiplying cleanly with user volume sliders from [ADR 0014](0014-game-options.md) so gameplay ducking never overwrites player preferences.
  - Drives a single lightweight **per-bus lowpass filter** (`cutoff_hz`, 20 Hz..20 kHz, bypassed when `>= 19_500 Hz`).

#### Minimal Ring 2 Addition to `platform.Audio` / `audio.Mixer`
Add one method to `platform.Audio`:
```blood
fn set_bus_lowpass(bus: AudioBus, cutoff_hz: f32, ramp_s: f32)
```
Implemented in `packages/audio` as a lock-free 1-pole / biquad lowpass per bus (6 floats of state per bus, zero allocations, smoothed cutoff ramp, included in `save_mixer` / `restore_mixer` snapshots and `MixerView`). This delivers 90% of the perceived value of bus DSP (pause muffling, slow-mo/underwater feel, heavy-hit ducking) at near-zero CPU cost.

### 3. Procedural Synth Recipes (`sfx.SynthDef` / `*.synth.toml`)

Procedural audio is **baked on load into PCM** and uploaded via the existing `platform.Audio.load_samples(samples, 1u32, 48_000u32)`—zero audio-thread DSP cost, 100% deterministic, and hot-reloadable in `sausage dev`:

```toml
# assets/sfx/coin_blip.synth.toml
seed = 42
variants = 4               # bakes 4 slightly jittered SoundIds into a Shuffle bag
duration = "180ms"
gain = 0.7

[[layers]]
wave = "square"            # sine | triangle | saw | square | noise | pink_noise
freq_start = 660.0
freq_end = 1320.0
freq_curve = "step_half"   # linear | exp | ease_out | step_half | custom Curve
env = { attack = "2ms", decay = "60ms", sustain = 0.4, release = "100ms" }
lowpass_hz = 4800.0
vibrato = { hz = 12.0, depth = 0.02 }
```

- **Pure-Blood Ring 1 synthesizer:** Runs in `packages/sfx` using `core` math—no C/FFI dependencies.
- **Layerable primitives:** Multiple oscillator/noise layers summed with soft-clipping, pitch envelopes, ADSR amplitude envelopes, biquad lowpass/highpass/bandpass filters, and optional bitcrush/overdrive.
- **Variation baking:** Setting `variants = N` deterministically perturbs seed-marked parameters (frequency, decay, filter cutoff) to bake `N` PCM buffers at load time and auto-wrap them in a `Shuffle` container.
- **Hot-reload:** Editing a `.synth.toml` re-bakes PCM and calls `audio.replace_sound` (ADR 0017), updating the sound live in ~30 ms without restarting the game.

### 4. Budgeting, Zero-Allocation Steady State, and Postel's Law

- `sfx.Bank` stores cues, shuffle states, active handles, cooldown timestamps (`time.SimTime`), and active snapshots in fixed-capacity pools (`@budget(max_heap_allocs: 0)` in `tick`/`play`/`set_param`).
- Authoring errors (unknown bus, inverted pitch range `[1.2, 0.8]`, `NaN`, missing clip, invalid frequency) emit structured `core.Diagnostic` with `code`, `path`, `expected`, `actual`, `did_you_mean`, and `fix`. Shorthand like `pitch = 1.0` (scalar instead of `[min, max]`) or `clips = "hit.ogg"` (single string instead of array) is accepted and normalized canonically.
- **Time coupling:** Cooldowns, layered delays, sequence resets, and snapshot fades advance on `time.SimTime` (defaulting to `WORLD` clock for gameplay cues and `REAL` clock for UI/pause snapshots).

### 5. Observability & Rewind

- `sfx.Bank.view()` returns a `@derive(std.Json)` struct (`active_handles`, `cooldown_drops`, `polyphony_steals`, `active_snapshots`, `effective_bus_gains`, `effective_bus_lowpass_hz`) merged into `.sausage/dev/state.json` alongside `audio`.
- Headless tests run `packages/sfx` directly over `platform.AudioProbe`—asserting shuffle non-repetition, cooldown throttling, switch routing, and synth PCM energy without opening a sound device.
- On `sausage dev` rewind or ADR 0020 DVR scrub, `sfx.Bank` restores its deterministic state alongside `audio.restore_mixer`.

## Consequences

- Games get FMOD-class day-to-day ergonomics (shuffle bags, surface switches, layers, cooldowns, polyphony caps, RTPC curves, mix snapshots, and procedural synth) with zero external middleware and zero audio-thread risk.
- `packages/audio` stays small, lock-free, and rock-solid—gaining only one per-bus lowpass filter.
- Real-time sample-accurate modular DSP graphs (e.g., granular wind synthesis or custom audio-thread node graphs) remain explicitly out of scope for v1; if ever needed, they can be added as an optional Ring 2 mixer source without changing `CueDef`.

## As Built
- **The bus lowpass** is a Butterworth state variable filter, 12 dB an octave. Its cutoff ramps by octaves. Between 18 kHz and 19.5 kHz the filtered sound gives way to the plain one, so it comes and goes without a click, and from 19.5 kHz on the samples are untouched. `save_mixer` keeps where a ramp goes, not where it is, as it does for gains. Snapshots of mixers from before are refused (`audio.snapshot_damaged`).
- **`unload_sound`** ([ADR 0027](0027-scoped-assets-and-transitions.md)) takes the id at once and never gives it again. What plays the sound plays on, a loop until it is stopped, and then the samples are freed.
- **A tick:** `clocks.step`, `bank.tick(clocks)`, and then the tick's `bank.play(cue, opts, params)`. Changes of parameters reach the mixer in one `adjust` in the next `tick`.
- **How long a play lasts** is counted on the `REAL` clock from `Audio.seconds` and the pitch, because the device plays on whatever the world's clock does. Cooldowns, delays and sequence resets run on the cue's `clock`.
- **A `Node` is one struct** with a `kind`, not an enum with a struct in each case: the compiler refuses default values and `std.Json` for types that contain each other.
- **`enable` in a loop** is a gain of 0, so that the layer is in step when it comes back. In a cue that plays once, the layer is left out.
- **The player's volume** goes to `bank.set_volume(bus, options.gain(bus))`. Once a bank has set a bus, `AudioOptions.play_at` would be written over. A bank without mixes and volumes leaves the buses alone.
- **The synth** has its own sine, power and logarithm out of `+ - * /`, so that a recipe gives the same bits on every machine. A test holds the hash of one.
- **Hot reload stays in Ring 1.** `Bank.add_synth` and `Bank.add_cue` with a name that is there put the new version in its place and unload the old samples. Loops begin again under their old handle. `audio.replace_sound` takes files, and only Ring 2 can call it.
- **`Bank.save` and `Bank.restore`** go with `audio.save_mixer` and `audio.restore_mixer`. A bank with other cues refuses the state (`sfx.other_bank`).

### Open
- `sausage dev` passes `set_bus_lowpass` and `unload_sound` on since version 3 of the table between `packages/guest` and `packages/runner`.
- `.sfx.toml`, `.synth.toml` and `.mix.toml` are assets since [ADR 0043](0043-show-and-data-assets.md). They are checked when saved; the game still gives the text to `read_cue` and the like in `on_reload`. The `Bank` lives in the game's show.
- `Bank.view` is not in `.sausage/dev/state.json` yet: a game or the runner has to put it there.
