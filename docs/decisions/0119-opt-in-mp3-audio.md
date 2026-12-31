# ADR 0119: Optional MP3 clips and streaming

- **Date:** 2026-12-31
- **Status:** Proposed
- **Amends:** [ADR 0016](0016-audio-as-built.md)
- **Builds on:** [ADR 0050](0050-audio-bus-graph-dsp-and-streaming.md), [ADR 0074](0074-core-and-optional-modules.md), [ADR 0114](0114-web-stack.md)

## Open questions

1. Should games be able to play MP3 directly or continue converting to Ogg Vorbis? **Recommend an optional runtime decoder** for games that need the original files. Keep Vorbis as the built-in streaming option. If the module is declined, keep the conversion advice.

Estimated decimal MB before tags, container overhead and pack compression, assuming the same average bitrate for both compressed formats. These are storage estimates, not measurements of equivalent audio quality.

| Material | MP3 | Ogg Vorbis | PCM16 WAV |
| --- | ---: | ---: | ---: |
| 128 × 5 s mono, 44.1 kHz, 64 kb/s | 5.1 | 5.1 | 56.4 |
| 3 min stereo, 48 kHz, 128 kb/s | 2.9 | 2.9 | 34.6 |

Either WAV example alone exceeds [ADR 0114](0114-web-stack.md)'s 7 MB first-pack budget. The two compressed examples together also need separate delivery or a lower bitrate.

## Context

The [third-party manifest](../../third_party/manifest.toml) pins baudio at `f153bb35295dcac128cccc9c97d8434ab084b5e0`. Its member list omits the upstream [capability-free MP3 package](https://github.com/Joseluk/baudio/blob/f153bb35295dcac128cccc9c97d8434ab084b5e0/pkg/baudio/mp3/package.blood). The [decoder at that revision](https://github.com/Joseluk/baudio/blob/f153bb35295dcac128cccc9c97d8434ab084b5e0/pkg/baudio/mp3/decode.blood) offers bounded whole-clip decode and a block reader. The [vendored tree](../../third_party/baudio/pkg/baudio/) lacks that package.

[Asset kinds](../../packages/assets/src/kinds.blood) list only `.ogg` and `.wav` for sounds. [Cook discovery](../../packages/cook/src/cook.blood) can skip unknown files before [sound validation](../../packages/cook/src/sound.blood) sees them. That validator recognizes likely MP3 bytes only to report a format error. The [sound branch](../../packages/cook/src/kinds.blood) copies validated bytes unchanged.

The [Blood mixer](../../packages/audio_baudio/src/mixer.blood) decodes Vorbis and WAV. The [SDL audio decoder](../../packages/audio/csrc/decode.c) has its own WAV reader and uses `stb_vorbis.c` for Ogg. [Stream keys](../../packages/assets/src/scope.blood) require `.ogg`. [Godot's import guide](https://docs.godotengine.org/en/stable/tutorials/assets_pipeline/importing_audio_samples.html) describes the CPU and storage trade-off and recommends WAV for short repeated sounds. The relative cost of these decoders on our browser targets still needs measurement.

A [developer reported pauses between loops](https://forum.godotengine.org/t/playing-a-continuous-music-loop-with-audiostreamplayer/5497) with both MP3 and Ogg. That report leaves the cause open. Test timing separately from successful decode.

## Decision

- **Ring.** Add `packages/audio_mp3` in Ring 1 with `caps: []` and only two direct dependencies, `platform` and `baudio.mp3`. No C dependency, FFI, mixer change or new device service. Keep decoding and stream timing out of Ring 0.
- **Module tier.** Under [ADR 0074](0074-core-and-optional-modules.md) the module is Optional. Only games that import it link the decoder and tables. Core assets, platform and default app presets never import it. Dev cook can depend on the pinned decoder for validation.
- **Reload tier.** On [Tier 0](../ARCHITECTURE.md) publish only validated bytes. Have the optional loader prepare a replacement before retiring the old clip or stream. Keep the last good version on failure and refuse packaging. Tier 1 has no audio work. On Tier 2/3 recreate the decoder from the asset key and frame position. Keep borrowed slices and decoder state out of saved game state. Recheck project settings and rescan on manifest changes.

### Playback

Use the existing [Audio service](../../packages/platform/src/services.blood) for [SDL](../../packages/audio/src/mixer.blood) and the [Blood mixer](../../packages/audio_baudio/src/mixer.blood) with either native or browser output. Accept trusted, bounded in-memory files. Check channel count, sample rate and frame products. Reject nonfinite samples and clamp finite overshoots to ±1 before submission.

- **Clips.** Call `baudio.mp3.decode(bytes, max_bytes)` with a caller budget (default 64 MiB decoded, upstream ceiling 256 MiB). Feed interleaved samples, channels and rate to `Audio.load_samples`. Release the temporary clip after loading. Return a diagnostic on refusal and unload the SoundId when its owner leaves.
- **Music.** Pin immutable compressed bytes for the lifetime of the borrowing `baudio.mp3.Decoder`. Open `Audio.open_pcm_stream` with the decoded format. Prime the queue and have the caller refill it outside simulation. Bound work by `stream_room` and a reusable block. `Decoder.read_into` returns frames. Pass only frames × channels samples to `Audio.push_pcm`. Retain any unaccepted frames for the next refill, as [SDL](../../packages/audio/csrc/streams.inc) can accept a prefix. On error discard the partial block, close the stream and report the failure. At EOF drain and close or reopen a decoder to loop.
- **Rewind.** [PCM checkpoints](../../packages/audio_baudio/src/checkpoint.blood) omit queued input. Save the intended playback frame separately from the decoder's read-ahead cursor. Reopen, decode and discard up to that frame, then prime the empty stream. This forward scan can take time.

### One project setting

In `sausage.toml` a game opts in with

```toml
[audio]
mp3 = true
```

Map an absent table or key to false. Add the same defaulted boolean to [Project](../../packages/cli/src/project.blood) and `cook.Setup`. Pass it through [project_cook_setup](../../packages/cli/src/assets.blood) for check, cook, dev and shipping across all targets. Reject unknown fields with the nearest spelling and invalid types with a boolean example. A backend selection, installed decoder or content pack cannot turn it on.

The switch admits sound assets. It cannot link code by itself. Before unknown-file skipping or freshness checks, identify MP3 source suffixes case-insensitively and preserve the existing `.data.*` escape for opaque data. With the switch off, issue the following `core.Diagnostic` without invoking the decoder. Use the same advice for likely MP3 bytes under a known sound suffix.

| Field | Example |
| --- | --- |
| code | `sound.mp3_disabled` |
| path | `assets/voice/call.mp3` |
| expected | WAV or Ogg Vorbis |
| actual | MP3 source |
| did_you_mean | `audio.mp3` |
| fix | Set `mp3 = true` under `[audio]` in `sausage.toml`, or convert the source to WAV or Ogg Vorbis. |

### Discovery, loading and distribution

1. Add `.mp3` to `Kind.Sound` for opted-in projects. Keep the original key, including the suffix, from [discovery](../../packages/cook/src/cook.blood) through typed keys, TOML scopes, reload and `.patty` lookup. Keep `call.wav` independent of `call.mp3`. Pass the same policy to asset validation and pack admission. Include the option and decoder revision in freshness checks. Invalidate deleted, renamed and disabled entries before packaging.
2. Align [library advice](../../packages/assets/src/library.blood) and [cook diagnostics](../../packages/cook/src/sound.blood). With support enabled, report mismatched suffixes and suggest renaming. Check compressed size before reading (proposed default 16 MiB per file, independent of the decoded clip budget). Use `Decoder.new` to scan MPEG Layer III framing and drain `read_into` in bounded blocks through EOF to catch payload errors. Reject tag-only, empty, truncated or unsupported files. Never publish partial results. Copy validated bytes unchanged. Report key, bytes, rate, channels and frames in text and JSON.
3. For scoped clips supply an optional `platform.AssetLoader` adapter that returns decoded `LoadReady.samples` with rate and channels. The [store](../../packages/assets/src/store.blood) already sends these to `load_samples`. Route MP3 requests as bytes to the adapter before any provider WAV/Vorbis decode. Refuse an unhandled MP3 clip with instructions to install the adapter. Never pass compressed MP3 to `load_sound` or the runner's ordinary sound replacement path. For music use `platform.Assets.try_read` and the module's PCM player. Keep the built-in [stream key](../../packages/assets/src/scope.blood) Vorbis-only.
4. In [mod_rules.blood](../../packages/assets/src/mod_rules.blood) reject every mod name ending in `.mp3` case-insensitively, including `.data.mp3`, at pack creation and mount. Return `mod.mp3` with the path and a WAV conversion example. Retain WAV byte validation. Never feed opaque mod bytes to this decoder.
5. Vendor `pkg/baudio/mp3` at the existing pin. Add [docs/mp3-notice.md](https://github.com/Joseluk/baudio/blob/f153bb35295dcac128cccc9c97d8434ab084b5e0/docs/mp3-notice.md) to manifest `notices`, update `upstream_hash` and `patched_hash`, and ship it with [LICENSE](../../third_party/baudio/LICENSE) and [THIRD-PARTY-NOTICES.md](../../third_party/baudio/THIRD-PARTY-NOTICES.md) wherever the decoder ships. Verify distribution rights separately for recordings.

## Rollout

| Slice | Scope / files | Needs | Acceptance proof | State |
| --- | --- | --- | --- | --- |
| 1 | On acceptance in that same commit add Amended by to ADR 0016 and strike its WAV/Vorbis-only bullet. Vendor notices and member, register workspace and Optional module, implement clip and block playback. | — | Verify hashes and notices. Use trusted `*.data.mp3` fixtures such as `voice.data.mp3` via existing [own-data pass-through](../../packages/cook/src/kinds.blood) before changing discovery. Compare whole and streamed synthetic mono/stereo PCM. Test limits and partial pushes. | planned |
| 2 | CLI project, cook setup, kinds, library, sound validation, mod rules | 1 | Compare typed and TOML defaults and typos. Test uppercase, disguised bytes, VBR, truncation, bad payload, disabled warm cache and both mod gates. | planned |
| 3 | Optional loader, scopes, pack and reload integration | 2 | Compare source, cooked and packed bytes. Resolve same-stem WAV and MP3 from code and TOML. Exercise adapter absence, failed edit, rewind, reload, rename, deletion and opt-out. | planned |
| 4 | Packaging and `compat/checks.toml` | 3 | Play clips and a three-minute track on SDL, native Blood and browser Blood. Measure peak memory, refill hitches and loop gaps. Enforce `@budget(max_heap_allocs: 0)` on warmed block refill. Compare stripped native and Wasm sections to baseline and verify default dependency graphs and link maps exclude MP3 code and tables. | planned |

## Alternatives considered

- Converting to Vorbis keeps the existing streaming path and similar storage at equal bitrate. It adds an authoring step and re-encoding can reduce quality.
- Expanding to WAV at cook time increases delivery size about 11–12× in the examples. A three-minute stereo track also exceeds the default decoded clip budget.
- Adding `dr_mp3.h` to SDL would duplicate the Blood decoder and require native build and maintenance work.

## Limits & risks

- **Small clips add up.** [Blood load_samples](../../packages/audio_baudio/src/mixer.blood) copies samples into a clip and keeps a second copy for restoration. The voice set above needs about 226 MB for those two float arrays alone. Load by scope and release unused clips.
- **Long tracks.** Streaming bounds decoded PCM, but the entire compressed file stays resident. A long frame can starve caller-driven refill. Track queued frames, underruns and decoder errors in text/JSON and the audio probe. Prefill ahead of hitches. Reopening for loops can add a gap. Use Vorbis when built-in streaming fits better.

## As built
