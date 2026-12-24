# ADR 0050: Audio Bus Graph, Bus DSP, Streaming, and Push-PCM Voices

- **Date:** 2026-12-24
- **Status:** Accepted
- **Builds on:** [ADR 0014](0014-game-options.md), [ADR 0016](0016-audio-as-built.md), [ADR 0021](0021-sound-cues-and-synth.md), [ADR 0027](0027-scoped-assets-and-transitions.md), [ADR 0043](0043-show-and-data-assets.md)

## Context

[ADR 0016](0016-audio-as-built.md) and [ADR 0021](0021-sound-cues-and-synth.md) established a lock-free, 64-voice, 48 kHz stereo mixer (`packages/audio`) with 5 flat buses (`Master`, `Sfx`, `Ambience`, `Music`, `Voice`), one 12 dB/oct lowpass per bus, a master limiter, offline deterministic rendering, rewind snapshots, and Ring 1 `packages/sfx` (`CueDef`, shuffle bags, RTPC, mix snapshots, `.synth.toml`).

Bringing full venue and match audio over from Godot in the first large game surfaces three concrete engine gaps:

1. **No bus routing or bus DSP effects:** Acoustic spaces need sub-buses and real-time bus effects—e.g. a PA horn sub-bus (highpass + lowpass + 3-band EQ + mild overdrive) and a band sub-bus feeding an acoustic space bus (stereo multi-tap slapback delay with damped feedback + reverb + limiter), while sidechain-ducking ambience under the PA bus. Without bus effects, games fake echoes by re-triggering 3× voices on the 60 Hz game thread (burning the 64-voice budget, missing feedback tails and reverb, and adding tick-quantized jitter).
2. **No streaming OGG playback:** [ADR 0016](0016-audio-as-built.md) decodes entire audio files into RAM (~46 MB and ~180 ms load stall per 4-minute stereo OGG). Games with multiple music tracks and long ambience beds need low-memory streaming.
3. **No real-time push-PCM stream voice:** Dynamic procedural audio beds (e.g. a seeded multi-voice formant crowd synthesizer or continuous wind/engine model) need to push short stereo/mono PCM blocks continuously into a mixer bus. Today `platform.Audio` only accepts static buffers (`load_samples`), leaving games with no Ring 1 path for continuous synthesis.

Per Hard Invariant #1, all game-specific audio orchestration (when horns, crowds, music, or announcers trigger) stays strictly in game code. Sausage provides only generic bus routing, standard DSP, streaming decode, and PCM push streams.

## Decision

Extend `packages/audio` (Ring 2, lock-free C mixer) with a fixed-budget routable bus graph, opt-in zero-allocation per-bus DSP, and ring-buffered streaming voices; expose dual-parity `.buses.toml` / Blood rack authoring in `packages/sfx` (Ring 1).

### 1. Fixed-Budget Bus Graph (`SA_BUSES = 16`)

- Keep slots `0..4` as the existing five standard `AudioBus` values (`0=Master`, `1=Sfx`, `2=Ambience`, `3=Music`, `4=Voice`) so [ADR 0014](0014-game-options.md) player volume sliders and existing callers remain unchanged.
- Add 11 user-routable **Aux buses** (`Aux0..Aux10`, indices `5..15`), addressed in `platform.Audio` via `AudioBus` (extended with `Aux0..Aux10`, `@repr(C, u32)`) and mapped to human-readable names in `packages/sfx` (e.g. `"space"`, `"pa"`, `"band"`).
#### Routing and publication

Each non-Master bus has one primary parent (default Master) and up to **two post-fader sends**. Master has no outputs except the device or offline render. A send adds a scaled copy of the post-limiter signal to another Aux input without consuming a voice. The receiving bus runs its effects once on the sum. Set its dry contribution to zero for a wet-only return. This lets two sources share a room at different levels while retaining their own dry paths, as in [Unity mixer sends](https://docs.unity.com/en-us/engine/6000.0/manual/audio/mixer/specifics) and [Unreal submixes](https://dev.epicgames.com/documentation/en-us/unreal-engine/overview-of-submixes-in-unreal-engine).

- Compile one dependency graph on the game thread. Add child → parent, sender → return and external detector source → compressor target edges. A compressor using its own input needs no edge. Reject invalid IDs, duplicate sends, sends to the dry parent, self-routing and cycles across **any combination** of edges. Report the named cycle and edge kinds in `audio.bus_cycle`. Break topological ties by slot number.
- Validate the complete rack, reserve effect storage and publish one immutable plan (routes, effects, bindings and order) via one queued command. Swap at a mix block boundary. On validation, allocation or queue failure keep the entire previous rack and report a diagnostic. Retire old storage only after acknowledgement. The callback walks fixed arrays in compiled order without graph traversal.
- Retain Aux slots by name across reloads, independent of declaration order. Reject removal of referenced names, including live voices, streams, cues, snapshots and queued starts. Reuse retired slots only after acknowledgement. Preserve unchanged effect state and ramp changed levels.
- Skip a silent bus only when there is no pending input, delayed tap, filter or reverb tail, envelope recovery or ramp. Track outstanding delay history through silent gaps. Bound recursive tails with an energy threshold and clear residual state before sleeping.

#### Player controls and sends

Keep rack trim, player volume, snapshot multipliers, dynamics and mute independent. Each bus multiplies these gains once at its gain stage. Keep `set_bus_gain` as the volume control used by options and `Bank`. Snapshot changes update a separate layer. Use the minimum of the authored, runtime and active snapshot lowpass targets.

For shared returns, compile the player volume and mute controls on the sender's dry ancestor path that the send bypasses. Apply those controls to the send before summation. Never apply a common ancestor twice. For example, a PA under Voice sending to a room under Master inherits Voice volume on the send, while Master still acts once on the final sum. Muting Voice stops new PA energy entering the room. Existing shared tails decay naturally. Category-specific inserts and snapshot processing on the dry ancestors stay on that path.

### 2. Opt-In Per-Bus DSP Chain (`packages/audio/csrc/mixer.c`)

Each bus has a fixed, deterministic DSP chain with ramped transitions. Optional effects start disabled and skip processing when bypassed:

```text
bus input (voices + streams + child buses + sends)
  -> 1. Tone    : Highpass (12 dB/oct SVF) + Lowpass (existing 12 dB/oct SVF) + 3-band Biquad EQ
  -> 2. Drive   : Soft saturation (pre-gain, drive, rational tanh waveshaper, post-gain, optional HF keep)
  -> 3. Delay   : Stereo 2-tap delay + damped feedback loop (max 2000 ms)
  -> 4. Reverb  : Stereo 8-comb / 4-allpass Schroeder/Freeverb with predelay (max 250 ms), damping, hipass, spread
  -> 5. Gain    : Ramped levels (5 ms) × compressor envelope × makeup gain
  -> 6. Limiter : Optional per-bus brickwall limiter (ceiling_db, fast attack, smooth release)
  -> accumulate into dry parent and up to two sends (Master goes to output)
```

The compressor detects its stage input by default. With `by`, use the named source’s post-limiter stereo peak for the corresponding frame. Apply one linked gain to both channels. Support threshold, ratio, attack, release and optional makeup gain (default 0 dB). Normalize `duck` with a required external source to the same descriptor. Keep the existing Master safety limiter active even with all optional stages bypassed.

#### Memory & Real-Time Discipline
- **Zero `malloc` on the audio thread:**
  - `Tone`, `Drive`, `Compressor`, and `Limiter` are tiny fixed structs embedded directly in `Mixer` (a few dozen floats per bus).
  - `Delay` (~768 KB for 2.0 s stereo `float` at 48 kHz) and `Reverb` (~232 KB for stereo predelay plus comb/allpass lines) are allocated **once on the game thread** when a bus first enables that effect, passed to the audio thread via the lock-free `Order` ring, and freed only after the audio thread acknowledges release (the exact same `atomic_uint users` / `old` retirement pattern `Sound` already uses in `mixer.c`).
- **Stability & Postel validation:**
  - Reject `NaN`/infinite values, negative times, `delay_ms > 2000`, `predelay_ms > 250`, `feedback_db >= -0.5` (guarantees a feedback multiplier below unity), invalid EQ frequencies (`< 20 Hz` or `> 20 kHz`), or invalid compressor settings such as ratio below one (`audio.bad_effect`).
  - Flush denormals (`|x| < 1e-15f -> 0`) inside every recursive filter, comb, and feedback loop so silent tails never stall CPU pipelines.
  - Smooth parameter transitions (`RAMP` = 5 ms) on gain/wet/dry/cutoff changes so live tuning in `sausage dev` never clicks.

#### `platform.Audio` additions (Phase A)

```blood
fn apply_bus_rack(rack: BusRackDesc) fails { core.Diagnostic }
fn apply_bus_mix(mix: BusMixDesc)
```

Use fixed-capacity `@repr(C)` descriptors across the service boundary. `BusRackDesc` carries the resolved buses, parents, trim, send destinations and gains, plus `BusEffects` with an enable mask and typed parameters for each effect. `BusMixDesc` batches the dynamic snapshot targets for all slots in one update. Keep existing volume and lowpass calls available. Names and TOML stay in Ring 1.

#### Rewind and loop hygiene

Save the compiled rack, slot bindings, dynamic layers and targets. Restore them together, clearing delay lines, filters, reverb and envelopes. Fade the live output over 20 ms around the transition. Offline renders start with clean effect state. Stream and scheduled command lifetimes follow §4.

### 3. Dual-Parity Authoring in `packages/sfx` (Ring 1)

Extend `packages/sfx` ([ADR 0021](0021-sound-cues-and-synth.md)) with a dual-parity **Bus Rack** (`sfx.BusRack` ↔ `*.buses.toml`, hot-reloadable via [ADR 0043](0043-show-and-data-assets.md)):

```toml
# assets/audio/venue.buses.toml
[buses.space]
parent = "master"
gain_db = -2.0
delay = { dry = 0.0, taps = [{ ms = 240, db = -9, pan = -0.3 }, { ms = 470, db = -14, pan = 0.35 }], feedback = { ms = 700, db = -22, lowpass_hz = 3000 } }
reverb = { room = 0.9, damping = 0.45, spread = 1.0, hipass_hz = 120, predelay_ms = 90, dry = 0.8, wet = 0.32 }
limiter = { ceiling_db = -1.0 }

[buses.pa]
parent = "voice"
sends = [{ to = "space", db = -9 }]
gain_db = -1.0
highpass_hz = 380
lowpass_hz = 5200
eq = [{ hz = 320, db = -3 }, { hz = 1000, db = 3 }, { hz = 3200, db = 4 }]
drive = { amount = 0.25, post_db = -4 }

[buses.band]
parent = "music"
sends = [{ to = "space", db = -3 }]

[buses.voice]
compressor = { threshold_db = -18, ratio = 3, attack = "5ms", release = "120ms", makeup_db = 2 }

[buses.ambience]
duck = { by = "pa", threshold_db = -28, ratio = 2.5, attack = "10ms", release = "400ms" }
```

- **Postel's Law:** Accepts either linear `gain` or `gain_db`, `Duration` strings (`"240ms"`) or numeric milliseconds, and a single EQ band or list; rejects unknown keys, cycles, or out-of-range values with `did_you_mean` and `fix`.
- **Named bus resolution:** `sfx.Bank` maps declared names onto `Aux0..Aux10` (built-in names `master`, `sfx`, `ambience`, `music`, `voice` keep slots `0..4`). TOML cues use `bus`. Blood cues use `CueDef.bus` for a slot or `CueDef.bus_name` for a name. `Bank.add_cue` resolves the name after the rack is loaded. Aux names occupy up to 63 UTF-8 bytes and receive slots in lexical order on first load.
- **Hot reload** applies the entire candidate rack as one transaction. Resolve all references and reject conflicting forms (such as both `duck` and `compressor`) before publication. Every rejection includes `code`, `path`, `expected`, `actual`, `did_you_mean` and `fix`.

#### Named snapshots (`*.mix.toml`)

Keep ADR 0021’s five built-in fields and shorthand. Extend typed snapshots and their text form with named bus overrides. Resolve names and send destinations when binding the bank. Reject duplicate targets and missing routes. Snapshot changes never edit topology.

```toml
fade_in = "120ms"
fade_out = "300ms"
music = 0.6

[buses.band]
gain_db = -12
lowpass_hz = 2400
sends = [{ to = "space", gain = 0.5 }]

[buses.space]
reverb_wet_scale = 0.75
```

For each active snapshot, interpolate gain, send and reverb wet multipliers from unity using its clock and easing. Multiply simultaneous contributions, retain the lowest interpolated cutoff in octaves and clamp final targets to supported ranges. Leaving all snapshots restores the current rack and player settings, including edits made during a fade.

### 4. Streaming OGG and push-PCM voices

Both producers use the same eight preallocated stereo float SPSC rings (`SA_STREAMS = 8`). Each stream has a generation-checked handle, a single producer and the mixer as consumer. Route through the regular resampler, gain ramp and bus chain.

```blood
fn open_ogg_stream(file: [u8], desc: StreamDesc, playback: StreamPlayback) -> StreamId
fn open_pcm_stream(channels: u32, rate: u32, desc: StreamDesc) -> StreamId
fn push_pcm(stream: StreamId, samples: [f32]) -> u32
fn stream_room(stream: StreamId) -> u32
fn set_stream_gain(stream: StreamId, gain: f32, fade_s: f32)
fn close_stream(stream: StreamId, fade_s: f32)
fn mix_frame() -> u64
fn stop_at(voice: VoiceId, fade: f32, stop_frame: u64)
fn close_stream_at(stream: StreamId, fade_s: f32, stop_frame: u64)
```

- `StreamDesc` specifies bus, gain, target queued frames and optional scheduled start. Capacity is a safety margin. Refill toward the target to control latency. A 128 KiB stereo float ring holds 16,384 frames, about 341 ms at 48 kHz. Validate the target against capacity.
- `push_pcm` accepts finite mono or interleaved stereo samples in [-1, 1]. Validate complete frames. Return frames accepted without blocking, including zero when full. The caller retains the unaccepted suffix. `stream_room` reports free source frames. On starvation, ramp to silence, count an underrun and ramp back on recovery. Normal EOF, scheduled silence and initial priming are separate states.
- The host owns an immutable copy of the compressed bytes before open returns. Asset unload or reload leaves an open decoder on that version. Release after both worker and mixer acknowledge retirement and rewind references expire. Budget the compressed bytes and decoder separately from the PCM ring. This is incremental decode from memory. File-backed I/O can follow later.
- Decode Vorbis in chunks of up to 4096 frames on a worker in live mode and synchronously before consumption in offline render. The callback never waits, opens files, allocates or calls the decoder. Preserve resampler phase across refill boundaries.

#### Playback and scheduling

`StreamPlayback` uses source PCM frames. Start at `start_frame` (default zero). With looping enabled, play up to exclusive `loop_end` (default EOF), then repeat from `loop_start` (default zero). This supports a one-time introduction like [Godot’s OGG loop offset](https://docs.godotengine.org/en/stable/classes/class_audiostreamoggvorbis.html). Require a nonempty in-bounds loop and a start before its end. Optional `crossfade_frames` defaults to zero and cannot exceed half the loop or the available first pass. Blend the last N frames with the first N loop frames and resume at loop_start + N. This shortens each repeat by N frames. Use zero for exact loop periods.

Reserve optional absolute 64-bit **48 kHz mixer frame** timestamps for voice and stream start and stop commands in A1. Implement scheduling in B2. Keep immediate commands as the default. Like [Unity’s scheduled playback](https://docs.unity.com/en-us/engine/6000.0/script-reference/unityengine/audiosource/playscheduled), this allows advance buffering and synchronized starts independent of game ticks. Prime streams before their start. Apply events at their exact offset inside a block, with submission order breaking ties. Stop timestamps begin the fade. Use bounded pending storage, reject overflow and count late events applied at the next available frame. An unready stream at its deadline counts as starvation. Never stall the callback.

#### Determinism and rewind

Keep device time, ring occupancy and completion observations out of replayable game state per ADR 0016. Use the mixer clock only for presentation scheduling. Offline tests use rendered frames and fixed producer steps with fractional frame carry for rates that do not divide evenly by tick frequency.

On restore, discard starts and stops submitted since the save and fade out streams opened since then. Restore saved pending commands with their remaining frame delays relative to the new render cursor. Preserve a surviving OGG stream’s playhead across live loop passes, as for resident music. Reopen stopped saved streams at their saved source position. Offline restores seek all saved OGG streams to the saved position and re-prime with saved resampler phase. Flush queued procedural PCM and refill from restored producer state. Invalidate in-flight refills from the previous generation before consuming new data.

### 5. Inspection and audition

- Extend `audio.BusView` and `.sausage/dev/state.json` with named routes, send levels, gain layers, effective cutoff, effect and bypass masks, compressor and limiter gain, peaks, clip counts, mute, solo and tail activity.
- Add dev-only bridge controls for mute, solo, per-stage bypass and peak/clip reset. Mute preserves configured gain. Solo keeps the selected input subtree and required output paths audible, including sends. Soloing a return isolates its wet output while keeping feeders and detector dependencies running. Bypass ramps around a stage without losing settings. Keep these overrides separate from authored assets and production controls.
- Expose per-stream state, sample rate, capacity, target, queued and free frames, consumed source frames and underruns, following [Godot’s generator diagnostics](https://docs.godotengine.org/en/stable/classes/class_audiostreamgeneratorplayback.html). Include aggregate underruns, late events and worst bus DSP time in `audio.MixerStats`.
- Extend `platform.AudioProbe` to record rack commits, snapshot targets, stream lifecycle, accepted frame counts and scheduled events for device-free tests. Keep dev bridge code out of production targets.

## Implementation notes

- The guest/runner table uses ABI 16. Rebuild the host and guest together. `AudioCue.start_frame` and `StreamDesc.start_frame` use zero for immediate playback. Each scheduled resident start reserves a voice. Each handle supports one pending stop.
- In `on_reload`, call `bank.reload_bus_rack(path, text)?` before registering named cues or mixes. Code-first callers use `bank.apply_bus_rack(rack)?`. Resolve a stream bus with `bank.bus(name)?`. `Snapshot` now owns named overrides and no longer derives `Copy`. `Snapshot.with_bus` is fallible and handles the five standard slots. Use `NamedMix` for Aux targets.
- The mixer coalesces snapshot changes separately from the command ring. It applies the newest complete targets for the active rack revision, even under queue pressure. A newly published stream waits for earlier rack commands before consuming PCM.
- The host limits compressed versions to 128 MiB and decoder memory to 32 MiB per mixer. Compact checkpoints share immutable source versions. Every 60 runner ticks the host releases versions absent from the current checkpoint, DVR, scrub position and tape. Exported takes embed each referenced compressed file once. Tape equality hashes game state, physics, audio controls and issued IDs, excluding device-dependent active sets, playheads and pending delays. Live restore blends from the last output sample over 20 ms. Offline restore is immediate.
- Run `sausage audio BUS mute|unmute|solo|unsolo|reset` or `sausage audio BUS bypass|enable STAGE` against a running dev session. Stages are `highpass`, `lowpass`, `eq`, `drive`, `delay`, `reverb`, `compressor` and `limiter`. Reset clears the peak and clip counters.

## Rollout Plan

| Step | Deliverable |
| --- | --- |
| A1 | Stable slots, combined graph, sends, gain layers, atomic rack application, scheduling fields and guest/runner ABI wiring. Bump `SAUSAGE_API_VERSION` with each incompatible change. |
| A2 | Tone, drive, linked compressor with sidechain, limiter and ramps. |
| A3 | Delay, reverb, tail tracking, storage retirement and rewind hygiene. |
| A4 | Blood and TOML parity, named snapshots, reload, inspection and dev audition controls. |
| B1 | PCM rings, resampling, lifecycle, pacing, telemetry and rewind. |
| B2 | Incremental OGG decode, offsets, loops, crossfades and scheduled voice and stream playback. |

Ship each step with corresponding offline sample tests and service probe coverage.

## Alternatives Considered

- **Single-parent routing alone** supports serial effects but cannot split a signal into independent dry and wet paths. Two bounded sends cover shared returns without duplicating voices or effect instances.
- **Arbitrary DSP graphs** allow effect reordering at the cost of more state, scheduling and rewind complexity. Keep a fixed chain and use another bus for serial processing such as post-reverb EQ.
- **Game-specific synthesis in Ring 2** would couple engine code to the driver game. Push-PCM lets game code generate continuous audio in Blood.
- **Baked effects** suit fixed sounds but cannot respond to changing live mixes or share a room across streams.

## Verification Plan

1. **A1** — Compare dry and wet impulse levels for two sources sharing a return. Verify independent sends, category mute, Master applied once and no extra voices. Reject mixed-edge cycles and invalid IDs. Reorder names, exhaust the queue and simulate allocation failure during reload. Verify stable slots and all-or-nothing publication.
2. **A2** — Check filter sweeps within ±0.5 dB, compressor threshold/ratio, stereo linking, makeup, sidechain attack and recovery, bypass ramps and limiter ceiling. Confirm unchanged output with optional effects disabled.
3. **A3** — Check impulse taps at 240 and 470 ms with pans -0.3 and +0.35, plus damped feedback at 700 ms intervals. Include silent blocks before taps. Check stereo reverb decay, eventual sleep, finite samples and zero residual echo after restore.
4. **A4** — Round-trip typed and text racks and snapshots. Check overlapping fades, options changes during fades, soloed returns and bypass persistence. Assert complete diagnostics for unknown names, conflicting keys, NaN and feedback at or above -0.5 dB.
5. **B1** — Render continuous pushed PCM across partial writes and wraparound. Check target latency, fractional frame carry, deliberate starvation and recovery, stale handles, rewind and probe counts.
6. **B2** — Compare streamed and resident OGG within sample tolerance. Test intro loops, crossfade periods, reload during decode, live continuity, offline seek/restore and synchronized events inside and across blocks. Repeat with different render chunk sizes.
7. **Real-time budget** — In `examples/sandbox_audio`, retain the median below 1 ms per 1024 frames with 64 voices and four fully active DSP buses. Report median, p99 and worst time for actual 256-frame blocks against their 5.33 ms deadline. Stress all 16 buses and eight streams separately. Verify zero callback heap allocations with an allocation hook, separate ASan and TSan runs for lifetime and race checks, and private `@budget(max_heap_allocs: 0)` wrappers for steady-state Blood paths.

Run the following after building native dependencies. The two native harnesses use Clang. `streams.ts` also runs on Windows, without `--sanitize thread`; `rack.ts` is for Linux only. The regular workspace tests also cover the file-to-mixer path and the guest ABI.

```sh
blood test packages/audio packages/sfx packages/platform packages/runner examples/sandbox_audio
SDL_AUDIO_DRIVER=dummy blood test packages/audio --asan
SDL_AUDIO_DRIVER=dummy blood test packages/audio --tsan
bun packages/audio/tests/rack.ts
bun packages/audio/tests/streams.ts
blood run --release examples/sandbox_audio
```

## Limits

16 buses (Master, four categories and 11 Aux), two sends per non-Master bus, eight streams and a fixed six-stage chain. Voices feed one bus. Defer per-voice and distance-dependent sends, convolution, HRTF, geometry-driven propagation and interactive music sequencing.
