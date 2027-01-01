# ADR 0016: Sound as Built

- **Date:** 2026-12-23
- **Status:** Accepted
- **Refines:** [ADR 0006](0006-native-backends-as-built.md), [ADR 0008](0008-build-run-dev.md), [ADR 0010](0010-record-and-loop.md)
- **Amended by:** [ADR 0119](0119-opt-in-mp3-audio.md)

## Context
`platform.Audio` was a sketch without a backend. A game needs sounds, the same in the shipped program and under `sausage dev`. Tests and agents have no ears, so what is heard must also be there as numbers.

## Use
```blood
pub fn on_reload(mut s: GameState) needs { platform.Audio } { s.hit = platform.Audio.load_sound(HIT_WAV).raw }
let voice = platform.Audio.play(platform.AudioCue { sound: s.hit, gain: 0.8f32, x: 4.0f32, far: 30.0f32 })
platform.Audio.stop(voice, 0.5f32)
```

`play`, `stop`, `adjust` (gain over time, pitch, pan, place), `set_bus_gain`, `set_listeners`, `load_sound`, `load_samples` and `seconds` are the whole service. `audio.Mixer` with the layer `audio.Live` is behind it. `sausage guide audio` has the details.

## Decision
1. **64 voices, mixed at 48 kHz in stereo.** SDL's stream fits that to the device. Five buses: Sfx, Ambience, Music and Voice flow into Master.
2. **The audio thread waits for nobody.** The game's thread puts orders into a ring, and the audio thread answers with atomics. Our code there takes no lock or memory and opens no file. SDL holds its stream's own lock around it.
3. **When all voices are busy, the one that matters least gives way:** first what fades away already, then the lowest `priority`, then what does not loop, then the quietest, then the oldest. The new cue takes part, so it can be the one that is dropped.
4. **Nothing clicks.** Every change of a level takes at least 5 ms, also when a voice gives way. Only a sound's own start is immediate.
5. **Too much is turned down, not cut off.** A peak above 0.98 turns the whole mix down at once, and it comes back over about a second. Below that, samples pass unchanged.
6. **NaN is refused, and a value out of range is brought into it,** each with a diagnostic. Nothing that is not a number reaches the mix.
7. **A sound with a place is heard once, by the nearest of up to 4 listeners.** It has its full gain up to `near`, falls with the square of the way left, and is silent at `far`. Straight to one side, the other ear gets a fifth. In split screen the panes share the speakers, so sounds pan half as far. Without listeners, a place does not count.
8. **The same bytes give the same id,** in the mixer itself, so a shipped game has it too.
9. **`play` always gives an id, and nobody can ask whether a voice still plays.** Both would depend on the device's clock. A game that keeps the answer in its state would no longer repeat itself, and every loop would say `same: false`. `seconds` tells the length, and a game can count ticks.
10. **Without a sound device the game plays on.** SDL's dummy device takes the sound, and there is one warning, `audio.no_device`.
11. **`audio.Mixer.open(.Offline)` has no device.** `render` gives the samples. The runner without a window uses it, 800 frames each tick.

## In `sausage dev`
The runner has the mixer, so sounds and music play on through a reload. When the state goes back (after a trap, a failed first tick, or a loop that starts again):

- Voices started since are cut, over 20 ms. So a loop does not pile up sounds.
- Loops stopped since start again. Bus gains, listeners and the gains of loops go back.
- What was playing then and still is, plays on from where it is. So music goes on across the passes of a loop.
- A change to a voice from the time that is undone does nothing: the voice is over. What a game holds outside of its state may still name one, as a show does that stops its sounds in `on_rewind`. `audio.unknown_voice` is only for a number that `play` never gave.

This is part of `host.Outside`, next to the physics snapshot. Voices get the same numbers in every pass. Older takes have no part for sound, and still work.

`on_reload` and `tick` may need `platform.Audio`. `draw` may not: it runs once more for each picture.

`.sausage/dev/state.json` has `audio`: the device, the voices with their gains, the buses with the peak since the last look, and what was dropped or refused. A loop's `trace.jsonl` has `heard`: each cue with its tick.

## Numbers
From `examples/sandbox_audio` on a Ryzen 9 7950X shared with other work, for a buffer of 1024 frames (21.3 ms):

| All 64 voices busy | Median | Worst seen in a few runs |
|---|---|---|
| Mono, at their own speed | 0.17 ms (0.8%) | 0.7 ms |
| Stereo, each at another pitch | 0.26 ms (1.2%) | 0.7 ms |

A 4-minute stereo track takes 46 MB of memory. Loading it takes 0.16-0.19 s from OGG and 0.03 s from 16-bit WAV.

## Checks
- `packages/audio/src/*_tests.blood`: levels, pan, pitch, fades, seams of loops, falloff, giving way and going back, by the samples. They also pass with AddressSanitizer, and with ThreadSanitizer while SDL's dummy device plays. A race planted on purpose is found.
- By hand: 16,000 damaged files under AddressSanitizer, and a second of mixing with a counter in `malloc`, which stayed at 0.
- `examples/sandbox_audio`: a scene, the cost, a device and none.
- `examples/dev_proof`: a loop that starts an endless sound does not pile it up, and 50 reloads load no sound twice.
- By hand in a virtual window with the dummy device: a jump and its landing were played.

Set `SDL_AUDIO_DRIVER=dummy` for tests. Without it, the test that needs a device's thread does nothing.

## Limits
- **A sound file is checked twice:** its frame in `packages/cook`, which may not use C, and the rest by the mixer when it loads.
- **Nobody has listened to it yet.** All checks are by number, with SDL's dummy device. The delay of a real one was not measured; SDL usually asks for 21 ms at a time.
- ~~**WAV and OGG Vorbis only.** An MP3 is refused, with the command that converts it.~~ *(Amended by [ADR 0119](0119-opt-in-mp3-audio.md): games may opt in to MP3 via `[audio] mp3 = true` and the optional `packages/audio_mp3` module.)*
- **Sounds are held whole in memory** until the mixer closes. Music is not streamed, and its first load stops the game for a moment.
- **Do not load OGG files from strangers.** Checksums find damage, not malice, and `stb_vorbis` was not made for hostile files.
- **No effects on buses,** such as reverb, delay, filters or ducking. `set_bus_gain` can duck by hand.
- **No Doppler,** and nothing is muffled behind walls.
- **Pitch over 1 lets high tones fold back,** as there is no filter before the cubic interpolation.
- **Cues start with the mixer's next 256 frames,** not at an exact sample.
- **Not on macOS yet.** The link list is that of `sdl3`, not tried. Windows came with [ADR 0034](0034-windows-as-built.md).
