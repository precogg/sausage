# ADR 0119: Opt in to MP3 sound import

- **Date:** 2026-12-31
- **Status:** Proposed
- **Builds on:** [ADR 0050](0050-audio-bus-graph-dsp-and-streaming.md), [ADR 0074](0074-core-and-optional-modules.md), [ADR 0114](0114-web-stack.md)

## Open questions

1. Does support need to include compressed playback from arbitrary MP3 bytes? **Recommend import only.** Games get the same cooked clip on all targets. Long tracks still need Vorbis for streaming.
2. Should an imported clip use its original extension in game code? **Recommend a logical `.wav` key.** It keeps the runtime and pack reader unchanged, at the cost of a naming rule and collision check.

## Context

A game may have short MP3 recordings it wants to use without a separate conversion step. A game with only WAV and Vorbis should ship no MP3 decoder or tables.

The [third-party manifest](../../third_party/manifest.toml) pins baudio at `f153bb35295dcac128cccc9c97d8434ab084b5e0`. Its member list omits the upstream [capability-free MP3 package](https://github.com/Joseluk/baudio/blob/f153bb35295dcac128cccc9c97d8434ab084b5e0/pkg/baudio/mp3/package.blood). The [decoder at that revision](https://github.com/Joseluk/baudio/blob/f153bb35295dcac128cccc9c97d8434ab084b5e0/pkg/baudio/mp3/decode.blood) offers bounded whole-clip decode and a block reader. The [vendored tree](../../third_party/baudio/pkg/baudio/) lacks that package.

[Asset kinds](../../packages/assets/src/kinds.blood) list only `.ogg` and `.wav` for sounds. [Cook discovery](../../packages/cook/src/cook.blood) can skip unknown files before [sound validation](../../packages/cook/src/sound.blood) sees them. That validator recognizes likely MP3 bytes only to report a format error. The [sound branch](../../packages/cook/src/kinds.blood) copies validated bytes unchanged.

The [Blood mixer](../../packages/audio_baudio/src/mixer.blood) decodes Vorbis and WAV. The [SDL audio decoder](../../packages/audio/csrc/decode.c) has its own WAV reader and uses `stb_vorbis.c` for Ogg. [Stream keys](../../packages/assets/src/scope.blood) require `.ogg`. [Godot's import guide](https://docs.godotengine.org/en/stable/tutorials/assets_pipeline/importing_audio_samples.html) describes the CPU and storage trade-off and recommends WAV for short repeated sounds. That supports a clip importer. Evidence for runtime MP3 streaming demand here is thin.

A [developer reported pauses between loops](https://forum.godotengine.org/t/playing-a-continuous-music-loop-with-audiostreamplayer/5497) with both MP3 and Ogg. That report leaves the cause open. Test timing separately from successful decode.

## Decision

- **Ring.** Ring 1 parses project settings, validates and converts in Blood without FFI. Ring 2 audio devices and browser imports need no codec changes. Ring 0 never depends on decoding.
- **Module tier.** Put `baudio.mp3` in the Dev [cook dependencies](../../packages/cook/package.blood) only. Core `assets` and `platform` keep their contracts. Optional `audio`, `audio_baudio`, sinks and `web_host` remain independently selectable. The shared CLI grows. Shipped games gain no decoder, even when opted in.
- **Reload tier.** Sound edits use [Tier 0](../ARCHITECTURE.md). Publish a replacement only after complete validation. Keep the last good live clip on a failed edit and block packaging. A manifest change reloads project configuration and rescans sources. Tiers 1–3 need no codec state.

### One project setting

In `sausage.toml` a game opts in with

```toml
[audio]
mp3 = true
```

Map an absent table or key to false. Add the same defaulted boolean to [Project](../../packages/cli/src/project.blood) and `cook.Setup`. Pass it through [project_cook_setup](../../packages/cli/src/assets.blood) for check, cook, dev and shipping across all targets. Reject unknown fields with the nearest spelling and invalid types with a boolean example. A backend selection, installed decoder or content pack cannot turn it on.

Before unknown-file skipping or freshness checks, identify MP3 source suffixes case-insensitively and preserve the existing `.data.*` escape for opaque data. With import off, issue the following `core.Diagnostic` without invoking the decoder. Use the same advice for likely MP3 bytes under a known sound suffix.

| Field | Example |
| --- | --- |
| code | `sound.mp3_disabled` |
| path | `assets/voice/call.mp3` |
| expected | WAV or Ogg Vorbis |
| actual | MP3 source |
| did_you_mean | `audio.mp3` |
| fix | Set `mp3 = true` under `[audio]` in `sausage.toml`, or convert the source to WAV or Ogg Vorbis. |

### Source to clip

1. With opt-in on, map `voice/call.mp3` to `voice/call.wav` in the cooker's source map. Use the logical name in typed sound keys, TOML scopes, reference checks, packs and reload notifications. Never write a sibling source file. Reject duplicate normalized outputs with both source paths and a rename fix. For mismatched sound suffixes report the actual format and suggest a rename. Never route MP3 into a stream.
2. Count source bytes before reading, with a proposed 16 MiB limit. Decode MPEG Layer III with `baudio.mp3.decode` and a 64 MiB decoded float limit. Require full decode, a nonempty clip, finite samples and [valid channel count and rate](../../packages/assets/src/wav.blood). An ID3 tag or sync prefix alone proves nothing. Report damaged, unsupported and oversized files separately. Discard partial output.
3. Preserve channel order and rate. Clamp samples to ±1, scale negatives by 32768 and positives by 32767, round ties to even and write interleaved little-endian PCM16 in RIFF/WAVE. Report clipped sample counts. Check length arithmetic and run `assets.check_wav` before publishing. Use decoded frame counts and discard metadata. Promise no sample-exact looping across encoders.
4. Track the original source path and digest, opt-in, decoder revision and conversion version in freshness checks. Invalidate previous outputs on toggle, delete or rename. Never ship a cached conversion after opt-out. Show source, key, format, frame count and input/output sizes in text and JSON cook reports.
5. Send the resulting ordinary sound through [Audio.load_sound](../../packages/platform/src/services.blood) on SDL and Blood. Browser [pack delivery](../../packages/web_host/src/packs.blood) feeds the same bytes to the Blood mixer and browser sink. Preserve [mod validation](../../packages/assets/src/mod_rules.blood). Raw MP3 bytes remain unsupported at runtime.

### Distribution

Vendor the pinned member, include its source and table notice, and retain [baudio's license](../../third_party/baudio/LICENSE) and [third-party notices](../../third_party/baudio/THIRD-PARTY-NOTICES.md), which credit adapted dr_mp3 code and tables. Verify attribution and distribution terms for tooling releases. Review patent exposure for intended territories before distribution. The switch makes no assertion of patent clearance or rights to recordings.

## Rollout

| Slice | Scope / files | Needs | Acceptance proof | State |
| --- | --- | --- | --- | --- |
| 1 | `packages/cli`, `packages/cook/src/cook.blood` | — | Compare typed and TOML defaults, false, true and typos. Verify disabled diagnostics for uppercase suffixes and disguised bytes, including warm caches. Preserve opaque data. | planned |
| 2 | `third_party/manifest.toml`, `workspace.blood`, `packages/cook` | 1 | Verify pinned notices. Decode synthetic mono, stereo, constant and variable bitrate fixtures. Check PCM endpoints, frame counts, clipping, truncation, tag-only input and both byte limits. | planned |
| 3 | Cook discovery, scopes, packs and reload | 2 | Resolve the same key from code and TOML. Reject collisions and streams. Edit, rename, delete and disable after a warm cook. Confirm stale output cannot ship. | planned |
| 4 | CLI packaging, `compat/checks.toml` | 3 | Play one cooked fixture through SDL, native Blood and browser Blood. Compare stripped WAV-only app code and Wasm sections against baseline. Verify all app dependency graphs and link maps exclude the MP3 decoder and tables. | planned |

## Alternatives considered

- Runtime adapters with `dr_mp3.h` for SDL and `baudio.mp3` for Blood would preserve compressed storage. They add two decoder paths, target-specific wiring and new runtime input validation.
- An external conversion command keeps the CLI smaller but moves tool installation, version control and reload invalidation to each game.

## Limits & risks

- **Small case.** An artist drops a second take beside a WAV with the same stem. Last-writer wins would change playback by directory order. Detect collisions before updating either asset.
- **Large case and pre-mortem.** Three minutes of 48 kHz stereo requires 69,120,000 decoded float bytes, over the proposed cap. Even smaller clips can inflate browser downloads. Report the estimated size and suggest Ogg Vorbis streaming. Measure representative packs before raising limits.

## As built
