# ADR 0075: Optional In-Game Voice Comms (`packages/voice` + `packages/voice_native`)

- **Date:** 2026-12-24
- **Status:** Accepted, phases 1 and 2 built: `packages/voice`, `packages/voice_native` and `packages/voice_dev`. Phases 3 and 4 are not. What changed from the first text, and why, is in [As built: phase 1](#as-built-phase-1) and [As built: phase 2](#as-built-phase-2); sections 1 to 6 say what is so now
- **Builds on:** [ADR 0001](0001-three-ring-workspace-and-dependencies.md), [ADR 0006](0006-native-backends-as-built.md), [ADR 0016](0016-audio-as-built.md), [ADR 0050](0050-audio-bus-graph-dsp-and-streaming.md), [ADR 0062](0062-netlab-chaos-and-multi-peer-harness.md), [ADR 0074](0074-core-and-optional-modules.md), [ADR 0079](0079-netcode.md), [ADR 0086](0086-online-play-under-sausage-dev.md)

## Context

Co-op, tactical, and social multiplayer games frequently rely on **in-game voice communication** as a core mechanic rather than an out-of-band Discord call—specifically:

1. **Simplex / half-duplex radio channels:** Push-to-talk (PTT) on selectable frequencies where one speaker holds the channel (or simultaneous transmissions collide with interference), heard through a band-limited radio filter with squelch/roger-beep cues.
2. **Spatial proximity voice:** Nearby players heard from their 3D world positions with distance attenuation, stereo panning, and optional shared room reverb, while distant players are culled before relay to save bandwidth.

Sausage already has most of the underlying machinery:
- **Transport:** `platform.Net` has reliable and unordered packets on several channels, over ENet, Steam's relay and `netlab`. A game opens its own link with `platform.Sockets`, and `netcode` has channels 0 and 1 of it.
- **Playback & Radio DSP:** `packages/audio` + `packages/sfx` ([ADR 0050](0050-audio-bus-graph-dsp-and-streaming.md)) already provide lock-free 48 kHz push-PCM streams (`open_pcm_stream` / `push_pcm` / `stream_room`) and a full per-bus DSP rack (`highpass`, `lowpass`, 3-band `eq`, `drive`, `compressor`, `duck`, `delay`, `reverb`, `limiter`).
- **Capture Library:** `SDL3` (already statically linked) provides cross-platform microphone enumeration and capture (`SDL_OpenAudioDeviceStream` on `SDL_AUDIO_DEVICE_DEFAULT_RECORDING`).

However, most games (single-player, local couch co-op, arcade) do not need voice chat, `libopus`, or OS microphone permissions. Per [ADR 0074](0074-core-and-optional-modules.md), voice must be a **strictly optional module** that adds zero binary weight, FFI, or permissions to games that do not import it.

## Decision

Two opt-in packages ([ADR 0074](0074-core-and-optional-modules.md)):

- **`packages/voice` (Ring 1, no FFI, built):** the `voice.Mic` and `voice.Codec` services, `MicProbe` and `PcmCodec` for tests, the packets, a jitter buffer for each voice, who may talk on a radio channel, who is in earshot, the mix, and views. It depends on `core` and `platform`.
- **`packages/voice_native` (Ring 2, built):** `voice.Mic` over SDL3 and `voice.Codec` over a static `libopus`. Beside it `packages/voice_dev`, for development only, keeps both open under `sausage dev`.

`packages/voice` knows channels, talkers with numbers, places and buses, and no concept of any game.

### 1. The services

They belong to `voice` and not to `platform`. The text with its promises is [services.blood](../../packages/voice/src/services.blood); in short:

```blood
pub service Mic {
    fn devices() -> Vec<MicDevice>
    fn open(device: u32) -> MicId fails { core.Diagnostic }     // 0 is the system's default
    fn close(id: MicId)
    fn set_muted(id: MicId, muted: bool)
    fn drain(id: MicId, mut out: [f32]) -> u32                  // never waits; keeps the newest 200 ms
    fn status(id: MicId) -> MicStatus                           // Closed, Open or Lost; muted; dropped
}
pub service Codec {
    fn open_encoder(options: EncoderOptions) -> EncoderId fails { core.Diagnostic }
    fn close_encoder(id: EncoderId)
    fn reset_encoder(id: EncoderId)
    fn encode(id: EncoderId, pcm: [f32], mut out: [u8]) -> u32  // 0: nothing worth sending
    fn open_decoder() -> DecoderId fails { core.Diagnostic }
    fn close_decoder(id: DecoderId)
    fn reset_decoder(id: DecoderId)
    fn decode(id: DecoderId, packet: [u8], mut out: [f32]) -> u32   // empty: a guess at one that was lost
    fn recover(id: DecoderId, next: [u8], mut out: [f32]) -> u32    // the lost one before `next`
}
```

All is mono at 48 kHz in frames of 20 ms (960 samples), as Opus and the mixer have it.

### 2. One link, and what goes over it

`netcode` uses channels 0 and 1. Voice has **2 (reliable, control) and 3 (unordered, speech)**. A link that carries both is opened with `voice.CHANNELS` (4) channels on both sides, which is the game's to do: `platform.Sockets.host(port, peers, voice.CHANNELS)`.

`poll` and `receive` hand out all that came over a link, and `netcode` counts a packet on a channel that it does not know as broken, and sends the guest away after 32 of them in a minute. So a layer stands between: `provide { voice.Beside(session.post()) } { host.hear(..) }`. It puts packets on 2 and 3 into a buffer for `Session.tick`, and passes on everything else unchanged. `netcode` was not changed for it, but for `Host.peer_of(member)`, a question that it could not be asked before.

Speech, one packet for each frame, little-endian:

```text
flags u8 (bit 0 end, 1 pause, 2 collision, 3 radio, 4 from the host, 5 to 7 version) · press u8 · sequence u16
· [radio: channel u16] · [from the host: talker varint] · the codec's bytes
```

Control: the host says `HI` (version, the frame size that it takes, your number) and a guest answers `HERE` (version, the channels that it listens to), both once a second and at each change; the host says `SORRY` for a press that it does not pass on. Saying it all again each second makes a reload of either side heal by itself, with no state about who knows what. **A guest sends nothing before the host's `HI`,** so a guest with voice does no harm to a host without it.

Measured at 20 kbit/s, an Opus frame of speech has 50 bytes, and 70 at most. Somebody who pauses for a third of the time sends 38 packets a second: 1.7 KB/s of Opus, and 3.7 KB/s on the wire with the heads of `voice` and what `netlab` reckons for UDP and ENet (40 bytes). Without a pause it would be 56 bytes 50 times a second, or 4.8 KB/s on the wire. The host sends the same again for each listener: eight talkers to 15 listeners are 440 to 580 KB/s. That is more than most home connections can upload, so a big session needs places, closed channels or a limit on who talks at once.

### 3. Who talks, and who hears it

**A talker is a `u32` that the game gives.** With `netcode` it is the member, 0 for the host, which stays the same over a new connection. `voice` does not depend on `netcode`: the host's game says `meet(member, host.peer_of(member))`, and a game with a session of its own says its own numbers. A person at the same machine as another is not told apart, as they share a microphone.

**What the host trusts a guest with is its own voice and nothing else.**

| A guest could | What happens |
|---|---|
| say that it is somebody else | It cannot: its packets have no talker, and one that has is broken. The host knows it by its connection |
| flood | 55 frames a second with 25 at once, and 5 control packets, for each guest; at most 32 packets of it are looked at in a tick. The rest is dropped and counted, and `floods(member)` tells the game, which may remove it. Nobody else's packets are dropped for it |
| hold a channel for ever | The hold ends 500 ms after its last frame, and after 60 s at the latest; then others come first for a second |
| hold all channels | Its first frame on one channel frees every other that it had |
| take all voices of a listener | Two for one talker at most |
| send broken packets, huge ones, or numbers that jump | They are checked before anything is done with them, and only its own voice is harmed |
| listen to a closed channel | `Channel { open: false }` is relayed only to those that the game admitted, whatever they tuned to |

What is in a frame goes on unread; the codec has to take any bytes. A guest trusts its host as it does for the game: it can say who talks. It cannot make a guest trap, or fill its memory.

**Radio.** The frames ask for the channel: the first takes it, each next one keeps it, the last gives it back. `Exclusive` lets one talk at a time and answers the others `Busy`, once for each press. `Mix` lets four talk at once and marks each as a collision. The sound of a radio is a rack on the bus that `Options.radio_bus` names (ADR 0050):

```toml
[buses.radio]
parent = "voice"
highpass_hz = 350
lowpass_hz = 3200
drive = { amount = 0.25, post_db = -3 }
```

**Near.** The game tells the host where mouths and ears are. The host sends a frame only to those within `far_m`; who was in earshot stays so for `edge_m` more. One whose place nobody told is not heard. Each machine places the voice by itself, with the mixer's own curve, from up to four listeners.

### 4. From packets to sound

- **Jitter buffer:** 16 frames for each voice. A word begins 60 ms after its first frame came. When more than 4 of 100 frames come after their turn, a guessed frame goes in between and all after it wait 20 ms longer, up to 200 ms; when 96 of 100 have time to spare, frames are melted into the next, up to four at once. Both happen in a quiet moment, or after a second in any case.
- **Clocks that do not agree** need nothing else: a fast microphone makes the time to spare grow, and a slow one makes it shrink. It is measured by when frames come and not by `stream_room`, which shows only the mixer's clock.
- **Loss:** `Codec.recover` when the frame after it is there, else a guess, fading out over five frames.
- **Two streams at most,** one for those near and one for the radio, open only while somebody is heard. Ring 1 decodes, places and mixes all voices into them.
- **Eight voices** (`Options.voices`). When more talk, the radio comes before those near, and then the loudest here. A newcomer has to be clearly louder to take a voice, so that nobody flickers. `left_out` in the view says who.
- **The player's side:** `press(target)` with a tail of 150 ms, `mute_mic`, `set_mic_gain`, a gate by loudness, and for others `mute` and `set_gain`. On the host `silence`.

### 5. Native backend: `packages/voice_native`

SDL3's recording streams and libopus behind the two services, see [As built: phase 2](#as-built-phase-2).

### 6. `sausage dev`, takes and privacy

- **The session is in the show, never in the state, and no rule reads it.** Nothing of it is on the tape: a take plays the same with voice and without.
- `Session.tick` asks `platform.Keeper.tick` how it runs. **A tick that runs again** (loop, scrub, replay, the way back from a trap) records, sends and plays nothing: the first one ends what is heard and mutes the microphone at the device, and the next live one goes on. In a tick that a new build takes over with, it leaves all as it is.
- **A reload** makes a new session. Within a second host and guests have found each other. The game says again who is muted, admitted and silenced, from its state or options.
- `Session` never writes to `Keeper`. On a link that `netcode` reads too, `netcode` keeps what the tick heard. **On a link with voice alone** the game has to keep a byte in each tick that is not `Kept` (`platform.Keeper.keep_tick(link.raw, [1u8])`), or `sausage dev` takes the tick for one that cannot run again (ADR 0086).
- `on_rewind`: `reset_playout()`.
- **What people say is private.** Samples and packets are in the buffers of `voice` and the mixer, and nowhere else. No view, event, diagnostic, counter, take, tape or note has them, nor the name of a device, which often is a person's.
- `Session.inspect()` is JSON and `SessionView.show()` text: the microphone's level and state, who holds each channel, for each voice how long frames wait, what is missing, late, put in and taken out, the streams, who was left out, bytes a second, and what each guest sent too much of.
- Bad options are refused with their field: `voice.bad_option`, `voice.bad_bitrate`, `voice.bad_distance`, `voice.bad_channel`. A bitrate from 6 to 128 is taken as kbit/s. Others: `voice.no_device`, `voice.no_mic`, `voice.version`, `voice.closed`.

## Rollout Plan

| Phase | Deliverable |
|---|---|
| 1 (built) | `packages/voice` (Ring 1): `Mic` + `Codec` services, `MicProbe` + `PcmCodec`, wire framing, jitter buffer, simplex radio arbiter, proximity distance culling + stereo Ring 1 panning, and pure loopback/chaos tests. |
| 2 (built) | `tools/build_deps.ts --with voice` (`libopus` pin) + `packages/voice_native` (Ring 2): `mic_sdl3.c` + `opus_shim.c` + native loopback/PLC tests + minimal `examples/sandbox_voice`. |
| 3 | Optional `packages/audio` upgrade: `set_stream_place` for multi-listener 3D spatialized streams + optional `SA_STREAMS` bump (8 → 16) + `sausage dev` runner extension wiring ([ADR 0074](0074-core-and-optional-modules.md)). |
| 4 | *(Follow-on, if needed by a game)* Open-mic preprocessing: optional acoustic echo cancellation (AEC) & noise suppression (`SpeexDSP` or `WebRTC APM` behind a separate optional dep) and UI device/test-meter widget in `packages/voice_ui`. |

## Alternatives Considered

- **Send raw PCM or ADPCM instead of Opus:** Raw 48 kHz mono 16-bit PCM is 768 kbps per talker (unusable for multi-peer relay) and has no packet-loss concealment. Opus is ~350 KB static C, BSD-licensed, industry-standard for VoIP, and gives 20 ms frames, DTX, FEC, and PLC out of the box.
- **Separate UDP socket or WebRTC stack:** WebRTC pulls in tens of megabytes of C++ dependencies, ICE/STUN/TURN complexity, and duplicates the connection the game already established. Piggybacking on `ENet`'s unreliable channel reuses NAT traversal/connection lifecycle and inherits `net.Chaos` testing for free.
- **Bake voice into `packages/audio` and `packages/platform`:** Forces every offline or single-player Sausage game to build/link `libopus` and expose microphone APIs. Keeping `packages/voice` + `packages/voice_native` optional avoids all cost for non-voice games.

## Verification Plan

1. **Ring 1 (`blood test packages/voice`):** built, see [what was measured](#what-was-measured).
2. **Native parts and the whole chain:** built, see [the proofs of phase 2](#proofs-of-phase-2). They are no `blood test`, for the reason given there.
3. **Interactive proof:** two processes over ENet with a radio's sound and somebody who walks about. **Not built.** `examples/sandbox_voice` has no window and nobody speaks to it.
4. **Isolation check:** built, in `dev_proof --voice`.

## Limits

- **No echo cancellation and no noise suppression.** A button and headphones do without; an open microphone beside loudspeakers needs phase 4.
- **All goes by the host,** which hears it. There is no server for voice and no direct way between guests.
- **No encryption of its own.** Direct links (ENet) are not encrypted, Steam's relay is. It belongs to the transport.
- **Consoles** may demand their own voice services. The two services are where they would go in.
- **One target at a time:** whoever talks on the radio is not also heard by those near.
- **The host decides by the place it knows,** so somebody who runs into earshot is heard a round trip later.

## As built: phase 1

### What changed from the first text

| Then | Now | Why |
|---|---|---|
| `Mic.open(device, rate)`, `Codec.open_encoder(rate, bitrate)` | No rate | There is one, and SDL3 converts by itself |
| `open` gives an id | It `fails` with a diagnostic | No device and no permission are ordinary, and an id of 0 says nothing |
| `list_devices(mut out)` | `devices() -> Vec` | A name has no fixed length. It is for a menu, not for a tick |
| `drain` | Keeps the newest 200 ms | SDL's queue grows without end while a game stands still |
| — | `reset_encoder`, `reset_decoder` | A new word must not begin with the end of another; opening anew would use the heap |
| — | `recover` | Opus' FEC is in the packet after the lost one, and `decode(empty)` cannot use it |
| `LoopbackCodec` | `PcmCodec` | It also has to fit a frame into few bytes, to test limits |
| Mode in two bits, talker in each packet | A flag, and the talker only from the host | A number that is not there cannot be forged |
| Unreliable packets | Unordered | `platform.Net` drops an unreliable packet that comes late (ADR 0079, section 15), and the jitter buffer could still use it |
| `Tune`, `Untune`, `KeyDown`, `KeyUp` | `HERE` each second, and frames that ask by themselves | No round trip before the first word, and nothing that can be lost or come in another order than the sound |
| Drift by `stream_room` | By the time that frames have to spare | `stream_room` shows one of the two clocks |
| A stream for each talker, `<= 8` or `<= 16` | Two for all | The mixer has eight for the whole game, music included |
| Talker as `u16`, "peer or seat" | `u32`, the member | A peer is another one after a new connection, and `netcode` never uses a member's number again |
| Link quality with static | Not built | Nobody needs it yet. A game can play static as a cue, with `level` and events |

### What was measured

Over `netlab`, from one guest by the host to another, so over **two** links with 100 ms round trip, 25 ms jitter, 5 % loss, 2 % twice and 1 % out of order each. Ten minutes of speech without a pause:

| | Microphone 200 ppm fast | 200 ppm slow |
|---|---|---|
| From mouth to ear, mean | 223 ms | 218 ms |
| Least and most | 202 to 267 ms | 201 to 263 ms |
| First and last two minutes | 219 and 225 ms | 216 and 220 ms |
| Frames that were not there in time | 11.2 % | 11.4 % |
| Lost by the lines alone | 9.75 % | 9.75 % |
| Frames put in, and taken out | 11, 16 | 15, 9 |
| Times that the mixer ran dry | 0 | 0 |

About 125 ms of it are the two links, and 20 ms the frame. Six frames are what 200 ppm make in ten minutes. On a line of 30 ms without loss it is 111 ms. With 10 % loss on one link 81 of about 800 frames were missing, and 6 holes of 10 ms were left. `PcmCodec` at 160 bytes a frame took 8.3 KB/s for each talker and listener; the rest is Opus' size, as in section 2. Phase 1 measured nothing with Opus; [phase 2 did](#with-opus).

The tests also have: sixteen machines with eight talking (two streams, four of eight left out), a guest that sends twenty forged, broken or huge packets in each tick, a host that does, reloads of either side, `netcode` beside voice, whose packets are the same to the byte as without it, and no heap in a tick of the host with seven guests and of each guest. Of 21 faults put into the code on purpose the tests found 19; the other two (gaps not filled, a microphone that is opened again and forgets that it was muted) got tests that find them.

### What phase 2 needed to know

- **libopus 1.6.1,** commit `22244de5a79bd1d6d623c32e72bf1954b56235be`, BSD with three clauses; its COPYING also names royalty-free patent licences and has to ship with a game. Static by CMake with tests, programs, `OPUS_DRED` and `OPUS_OSCE` off (those two add neural networks, and are off by default), and the float API and hardening on, as they are by default. It is an optional archive: `build_deps.ts --with voice` (ADR 0074, Rule B).
- **Encoder:** `OPUS_APPLICATION_VOIP`, bitrate, `OPUS_SET_DTX(1)`, `OPUS_SET_INBAND_FEC(1)`, and `OPUS_SET_PACKET_LOSS_PERC` from `loss_pct`: without it there is no FEC. `max_data_bytes` is the length of `out`. A packet of 2 bytes or fewer need not be sent: return 0. `reset_*` is `OPUS_RESET_STATE`.
- **Decoder:** `decode` of an empty packet is `opus_decode_float(d, NULL, 0, pcm, 960, 0)`, and `recover(next)` the same call with `next` and `decode_fec = 1`. A negative result, or a length other than 960, is 0. The bytes come from strangers: fuzz it under ASan.
- **SDL3:** `SDL_OpenAudioDeviceStream` begins paused, so `open` has to resume. Device 0 stands for `SDL_AUDIO_DEVICE_DEFAULT_RECORDING`. `SDL_GetAudioStreamData` gives bytes, or -1. Drop what is older than 200 ms, also when nobody drains. Mute is pause and clear. `SDL_EVENT_AUDIO_DEVICE_REMOVED` makes it `Lost`.
- **Permission:** macOS needs `NSMicrophoneUsageDescription` in a bundle, and asks at `open`.
- **`sausage dev`:** a line in `known_modules` of `packages/cli/src/modules.blood` and an adapter like `net_dev`, with `Mic` and `Codec` as layers. The microphone stays open over a reload: `open` of the device that is open gives the same id. A build that is replaced may not close its encoder and decoders, so the adapter has to free those of a build that is gone.
- **A `Session` that is not closed** leaves its small buffer behind with the old build. In development that is once for each reload.

## As built: phase 2

### What is there

- **`bun tools/build_deps.ts --with voice`** fetches libopus from `gitlab.xiph.org/xiph/opus` at the pinned commit, checks that the sources are that commit and unchanged, and builds it as a static library of 1 MB. `--with` takes any name in the table `OPTIONAL` of the script, several of them, and `--all` takes them all. Without either nothing of it is fetched, built or staged. The libraries, SDL3's headers and the licence are staged into `packages/voice_native/vendor/`.
- **`packages/voice_native`:** `csrc/opus_shim.c` has at most 128 encoders and decoders in a table, by numbers that are never used twice, and takes them in batches. `csrc/mic_sdl3.c` has the one microphone. [voice_native.h](../../packages/voice_native/csrc/voice_native.h) says what each function promises. `voice_native.Mic` and `voice_native.Opus` are the layers for `app/`, which also provides `voice_native.Raw`.
- **`packages/voice_dev`** is what `net_dev` is for sockets (ADR 0074, Rule D): the layers of the same names for a game under `sausage dev`, with the device and the codecs in the program around it.
- **`sausage build` puts `licenses/opus.txt` beside the program,** among the licences of all else that ships ([ADR 0074](0074-core-and-optional-modules.md#licences)).
- **`sausage check` refuses `voice_dev` in what ships,** and a game that uses `voice_native` where the library is not built is told `bun tools/build_deps.ts --with voice`.

### What is different from the plan

| Planned | Built | Why |
|---|---|---|
| Tests with `blood test packages/voice_native` | `tests/native.ts` and `tests/fuzz.ts` in the package, `examples/sandbox_voice`, and `dev_proof --voice` | Blood links a package to test it, and refuses all of its tests where a library is missing. `blood test` has to stay green for everybody who did not build libopus, so `voice_native`, `voice_dev` and the example have no `test`. `blood check` and `blood lint` do read them |
| Mute: "the system sees that nobody listens" | It does not | Mute is pause and clear, as planned. But SDL keeps the device open while a stream is paused, reads it and throws away what it reads. So nothing gets as far as the engine, and the system may still show the microphone as in use until `close_mic`. The texts of phase 1 said otherwise and are corrected |
| `SDL_EVENT_AUDIO_DEVICE_REMOVED` makes it `Lost` | For a device that was chosen | SDL moves the default (`DEFAULT_DEVICE`) to the next one by itself, and gives silence when there is none |
| What SDL says of a fault, in the diagnostic | Left out | It can have the name of the device in it (section 6) |
| `--only core` (ADR 0074) | Not built | Nobody asked for it, and it would change what everybody gets |

### The decoder and strangers

Every length from Blood is checked in C, and so is everything a packet says. A packet that does not stand for exactly 20 ms is refused, `recover` with one that nobody can read is a guess, and what comes out is finite and within -1 to 1. An id that is closed or was never given answers like a decoder that cannot read.

`tests/fuzz.ts` runs libFuzzer over the shim and a libopus of its own, both with the address and the undefined behaviour sanitizer, with packets that begin as real ones: **40 seconds, 13,379 runs, no fault.** To see that it can find one, the check of `offset` was taken out: it was found within 8 seconds. That is a short run. Whoever has a machine to spare should let it run for a night, with `--seconds`.

### Under `sausage dev`

- **A new instance of the game says that it begins.** What was opened before is then the old build's. When the next tick is one that counts, the old codecs are freed; when the new build does not go on, the new ones are. So no game has to close anything before a reload.
- **The microphone is what the game wants, and what there is.** In a tick that is not live, `open`, `close` and `set_muted` change only the first; the next live tick makes the second follow. So a build on trial can neither close the microphone nor open it, and one that opens the device that is open gets the same id and loses no sample.
- **In a tick that runs again the device is held:** it gives nothing, and what it had is thrown away.
- **A game that stands still is held after 120 frames,** at a trap or in the timeline. Before that the newest 200 ms wait in SDL's queue, and are thrown away.
- `modules.voice_native` in `state.json` has whether it records, how many samples were drained and dropped, and how many frames were encoded, recovered and guessed. It has no name and no sound.

### Proofs of phase 2

**No real microphone was opened, by any of them.** SDL reads a file (its `disk` driver) or silence (`dummy`) in its place. The driver is set above every setting of the machine and its name is read back before anything opens; the game of `dev_proof` opens nothing unless the only device has the name that SDL gives to the one it makes up.

| Proof | What it shows |
|---|---|
| `bun packages/voice_native/tests/native.ts` | The C by itself: samples of the device come out unchanged and in order, the newest 200 ms are kept, mute, hold, unplugging, refusals. Lengths, odd input, reset, freeing by build. No heap in 150 frames. Also with `--sanitize` |
| `blood run --release examples/sandbox_voice` | The voice of a file through the microphone, `voice.Session`, Opus, two bad lines, `Session` again and a mixer. The table below. The adapter in one process |
| `blood run examples/dev_proof -- --voice` | A game under the real `sausage dev`: five reloads, a build that traps on trial, a loop, new code in the loop, a trap and its fix. The microphone keeps its id and the codecs do not pile up. Neither the file's sound nor the device's name is in any file that `sausage dev` wrote. The code of `sausage guide voice` builds. A game without voice has none of its symbols and not its licence |

Of eight faults put into the C on purpose, `sandbox_voice` found seven. The eighth, a game that stands still and is not held, got a check that finds it.

### With Opus

A made-up voice, a buzz through three moving resonances with hisses, in words of 1.5 s with pauses of 0.9 s, for 60 s at each setting. One line of `netlab`, with the faults of phase 1 but for the loss. Each frame is played 200 ms after it was said, so that only what is lost is missing.

| Setting | Loss | Packets/s | Opus B/s | Wire B/s | Lost frames recovered, guessed | Off by | Lost frames off by | Broken |
|---|---|---|---|---|---|---|---|---|
| **20 kbit/s, FEC, DTX (what a session uses)** | 0 | 38 | 1677 | 3588 | – | 3.6 dB | – | – |
| | 5 % | 38 | 1677 | 3632 | 95, 17 | 3.7 dB | 4.8 dB | 0.1 % |
| | 15 % | 38 | 1677 | 3628 | 283, 99 | 4.3 dB | 6.6 dB | 2.1 % |
| without FEC | 0 | 38 | 1889 | 3800 | – | 2.7 dB | – | – |
| | 5 % | 38 | 1889 | 3849 | 0, 112 | 3.2 dB | 10.3 dB | 2.7 % |
| | 15 % | 38 | 1889 | 3843 | 0, 382 | 5.0 dB | 12.7 dB | 8.6 % |
| without DTX | 0 | 50 | 1773 | 4233 | – | 3.6 dB | – | – |
| | 5 % | 50 | 1773 | 4295 | 90, 57 | 3.8 dB | 5.3 dB | 0.3 % |
| 12 kbit/s | 0 | 38 | 1017 | 2928 | – | 3.0 dB | – | – |
| | 5 % | 38 | 1017 | 2961 | 0, 112 | 3.6 dB | 10.5 dB | 2.9 % |
| 16 kbit/s | 0 | 38 | 1531 | 3442 | – | 2.9 dB | – | – |
| | 5 % | 38 | 1531 | 3485 | 0, 112 | 3.4 dB | 10.2 dB | 2.6 % |
| 32 kbit/s | 0 | 38 | 2846 | 4757 | – | 2.5 dB | – | – |
| | 5 % | 38 | 2846 | 4820 | 95, 17 | 2.6 dB | 3.6 dB | 0.1 % |

"Off by" is how far sixteen bands from 150 to 7000 Hz are from what was said, in the frames with a voice; "broken" are those that are off by 6 dB more than without loss. **These are stand-ins.** They tell one setting from another on this voice, and are neither PESQ or POLQA nor a listening test, and nobody has listened to real speech through it. `--listen DIR` writes what was heard as WAV files.

What follows from it:

- **Error correction pays for itself on a bad line and costs a little on a good one.** With it a lost frame is half as far off. Without loss it takes about 1 dB of the quality at the same bitrate, as part of each packet repeats the one before.
- **At 16 kbit/s and below Opus repeats nothing** when it expects 10 % loss: it has no room, and each lost frame is a guess. 20 kbit/s is the least that has it, and stays the default.
- **DTX saves packets, not Opus' bytes:** silence is small anyway, but each packet weighs 46 bytes more on the wire. Here it is 15 %; the longer the pauses, the more.

The whole chain with this voice, from one guest by the host to another, over two such lines (compare [phase 1](#what-was-measured)):

| | Two lines of 30 ms, no loss | 5 % loss each | without FEC | without DTX |
|---|---|---|---|---|
| Wire, guest to host | 3.6 KB/s | 3.7 KB/s | 3.9 KB/s | 4.3 KB/s |
| Wire, host to one listener | 3.7 KB/s | 3.7 KB/s | 3.9 KB/s | 4.3 KB/s |
| From mouth to ear | 115 ms | 220 ms | 220 ms | 215 ms |
| Frames that were not there in time | 0 | 11.4 % | 11.4 % | 10.4 % |
| How alike the swell of the two sounds is, 1 at best | 0.98 | 0.94 | 0.91 | 0.95 |

A frame of speech takes 117 µs to encode and 11 µs to decode, the median on a Ryzen 9 7950X. A game with voice is 0.8 MB bigger.

### Limits of phase 2

- **Only Linux has run it.** The flags for Windows and macOS are those of `sdl3` with `opus` added, and nobody has linked them.
- **Nobody has spoken into it.** Real devices, their drivers, the system's question for permission and a Bluetooth headset that comes and goes are untested. That is a check for a person, in `compat/checks.toml` as `voice-microphone`.
- **A pause is silent.** The session fades to nothing when DTX begins and does not play Opus' comfort noise. In a room with noise at -51 dB the pauses have a faint breath of -62 dB now and then and nothing between. A louder room would make that audible.
- **`build_deps.ts` without `--with` does not touch what `--with` made.** After a new pin of SDL3, run it with `--with voice` again, or `voice_native` keeps the old one.

## What later phases have to weigh


`set_stream_place` places a stream, and all who are near share one. To place each by the mixer would take a stream for each, and `SA_STREAMS` would have to grow. What it would gain over the mix in Ring 1 is the room's reverb for each voice by itself, and four panes with full separation.

## Open questions

1. **How many may talk at once by one host?** Nothing limits the host's upload today. *Recommended: leave it to channels and places until a game with more than eight machines needs it, then drop the least important near voices on the host.*
2. **Should the microphone stay open while no button is down?** Now it does, muted or not as the player chose, and what it hears is thrown away at once. Opening takes too long for a button. *Recommended: keep it so, and say it in the game's menu.*
3. **Should mute close the device,** so that the system's sign goes out? Opening it again can take some 100 ms, and may move a Bluetooth headset between its two modes each time. *Recommended: no. Mute stays instant, and a game's menu closes the microphone with `close_mic` for whoever wants it off.* **Decided 2026-12-25 by the user: as recommended.**
4. **Should a pause play comfort noise?** The codec can do it; the session would have to ask for it between the packets. *Recommended: yes, when somebody has listened to real rooms and hears the gaps.* **Decided 2026-12-25 by the user: as recommended, so a pause is silent for now.**
5. **Near and radio at once,** as with a real handset? *Recommended: when a game asks. The same frame could go out with two heads, without a second encoder.*
