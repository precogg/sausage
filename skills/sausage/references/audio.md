# Sound: platform.Audio

on_reload and tick may need it; draw may not.

  s.hit = platform.Audio.load_sound(platform.Assets.read("hit.ogg")).raw   In on_reload. WAV or OGG Vorbis in assets/
  s.beep = platform.Audio.load_samples(samples, 1u32, 48_000u32).raw Samples of -1 to 1 you made
  let v = platform.Audio.play(platform.AudioCue { sound: s.hit, gain: 0.8f32 })
  platform.Audio.stop(v, 0.5f32)                                     Fades over half a second
  platform.Audio.stop_all(0.5f32)                                    All of them, loops and music too

- Optional MP3 (ADR 0119). Set mp3 = true under [audio] in sausage.toml and add audio_mp3 to the packages that play it. Cook keeps the original lowercase .mp3 key and bytes. Use trusted files up to 16 MiB. Mods must use WAV.
- For clips, audio_mp3.load(key, bytes)? returns a SoundId. The decoded limit defaults to 64 MiB. Call platform.Audio.unload_sound(id) when done. For sounds in scopes, open audio_mp3.Session.open(), provide audio_mp3.Loader(session.handle) over your existing platform.AssetLoader throughout loading, and close the session afterwards. Pump across ticks until the batch settles.
- For music, get bytes with platform.Assets.try_read(key) and keep audio_mp3.Player.open(key, move bytes)? in the show. Call player.refill()? outside simulation, often enough to keep the queue full. Each call submits up to 1152 frames. player.stats.text() and std.json.encode(player.stats) show the queue. player.reload(desc, frame)? prepares a replacement at the intended playback frame. Call player.close() when done. The built-in streams list still takes Ogg Vorbis only.
- A cue has bus (Sfx, Ambience, Music, Voice), gain 0 to 4, pitch 1/8 to 8, pan -1 to 1, looping, fade_in and priority.
- A place: x, y, z, near and far. far over 0 turns it on: full gain up to near, silent at far. Tell where the ears are every tick: platform.Audio.set_listeners([camera.ears(s.hero.pos)]), one for each pane.
- adjust changes a voice that plays: platform.VoiceChange { voice: v.raw, flags: platform.VOICE_PLACE, x, y, z }. flags can also have VOICE_GAIN (over `seconds`), VOICE_PITCH and VOICE_PAN.
- Music: keep its voice in the state and start it only when there is none, or each reload starts it again: if s.music == 0u32 { s.music = platform.Audio.play(...).raw }. Give it a high priority.
- 64 voices. When all are busy, the lowest priority gives way, then what does not loop, then the quietest, then the oldest.
- You cannot ask whether a voice still plays, as the answer would differ from run to run. Count ticks against platform.Audio.seconds(sound).
- In sausage dev, sounds play on through a reload. When a loop starts again, what started in it is cut, and music goes on.

For a rack, use bank.reload_bus_rack(path, text)? in on_reload with a .buses.toml file. Named buses feed a parent and up to two shared sends. Snapshots in .mix.toml multiply their levels independently of player volume.
- Sound or stream? A sound is decoded whole: 10 MB for each minute in stereo. It starts at once, and 64 play together. Take it for all that is shorter than about 10 seconds, and for what is played often. A stream is decoded while it plays and stays as small as its file, about 1 MB a minute or less; at most 8 play together, and it has to be an .ogg. Take it for music and long beds of sound, from about 30 seconds on. Between the two, take a stream if one of it plays at a time.
- Stream long clips with platform.Audio.open_ogg_stream(file, platform.StreamDesc {}, platform.StreamPlayback { looping: 1u32 }). When a scope loads them, name them in its streams and call store.open_stream(assets.AssetKey.stream("music/arena.ogg")?, platform.StreamDesc { bus: .Music }, platform.StreamPlayback { looping: 1u32 }). The stream has a copy of the file of its own, so music goes on when the scope is over; the game ends it with platform.Audio.close_stream(id, 1.5f32). In `sausage dev` a saved file runs on_reload, and what plays keeps the old one until the game opens it again. For generated samples, open_pcm_stream accepts mono or stereo. push_pcm returns the frame count accepted. Retain the rest.
- Schedule a cue or stream by start_frame on the 48 kHz mix_frame() clock. Keep it out of simulation decisions.
- In dev, use sausage audio BUS mute|unmute|solo|unsolo|reset or sausage audio BUS bypass|enable STAGE. Stages are highpass, lowpass, eq, drive, delay, reverb, compressor and limiter. reset clears meters.

What was heard, without ears:
- .sausage/dev/state.json: audio has the voices, the buses with their peaks, and what was dropped or refused.
- trace.jsonl of a loop: `heard` has each cue with its tick.
- In tests/: provide platform.AudioProbe(box), call platform.next_audio_tick(box) each tick, and look at its cues.
- Levels as numbers: audio.Mixer.open(.Offline), then render(frames). This needs a package that may use FFI, such as app/.
- app/ --smoke N reports `audio`. SDL_AUDIO_DRIVER=dummy keeps a run silent.
