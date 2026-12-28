# Players Who Talk to Each Other: voice

Radio channels, where one talks at a time while a button is down, and voices that are heard from where somebody stands. All goes over the link that the session has already, by the host. A game that does not name the package has nothing of it, and one that does records nothing before it calls `open_mic`.

Two packages: `voice` has the session and is all that game/ sees; `voice_native` has the microphone (SDL3) and the codec (Opus), and only app/ names it. A release of the engine has its library. In a checkout it is built once, in the engine's folder:

  bun tools/build_deps.ts --with voice

## The smallest wiring: a radio

It goes on from the game of `sausage guide online`. In game/package.blood, app/package.blood and tests/package.blood, as a dependency:

  Dep { name: "voice", source: .Path { path: "../.sausage/packages/voice" } }

In app/package.blood also the native part:

  Dep { name: "voice_native", source: .Path { path: "../.sausage/packages/voice_native" }, allow_ffi: true }

In app/src/main.blood `voice_native.Raw` beside sdl3.Raw, with it in the `needs` rows that have sdl3.Raw, and `voice_native.Mic, voice_native.Opus` beside net.Sockets, in both places. In tests/, which never record: `voice.NoMic, voice.PcmCodec(box)`, with `let box = std.hot.box_new(voice.PcmCodecState.new())`. Under `sausage dev` nothing has to be named, but restart it once: it builds the program around the game with the microphone in it.

All of game/src/talk.blood:

  namespace game

  priv const RADIO: u32 = 1u32

  pub struct Talk { pub v: voice.Session }

  /// Beside Host.open and Guest.open of netcode: each build has a new one, as they are.
  pub fn open_talk(host: bool, link: platform.LinkId) -> Talk needs { voice.Mic, voice.Codec } fails { core.Diagnostic } {
      let options = voice.Options { link: link.raw, channels: [voice.Channel { id: RADIO }].to_vec() }
      let v = if host { voice.Session.host(move options)? } else { voice.Session.guest(move options)? }
      // Only when the player wants it: ask, and keep the answer in the game's options. Without one it only listens.
      try { v.open_mic(voice.DEFAULT_DEVICE)? } catch { core.Diagnostic { .. } => () }
      let _ = v.tune(RADIO, true)
      Talk { v }
  }

  /// Once in each tick, after netcode has read the link.
  pub fn talk(mut t: Talk, to: voice.Target) needs { platform.Net, platform.Audio, platform.Keeper, voice.Mic, voice.Codec } {
      t.v.press(to)
      t.v.tick()
      // Here a game shows who talks, and plays a busy tone or a squelch.
      while t.v.next_event() is .Some(_) {}
  }

  /// When the player leaves the session.
  pub fn hang_up(move t: Talk) needs { platform.Audio, voice.Mic, voice.Codec } { t.v.close() }

In game/src/online.blood:

- Both ends of the link need `voice.CHANNELS` channels in place of 2: `platform.Sockets.host(port, netcode.places(8u32), voice.CHANNELS)` and `platform.Sockets.connect(address, port, voice.CHANNELS)`. netcode has 0 and 1, voice 2 and 3.
- `Show` gets `pub talk: Option<Talk> = .None`, and `connect` ends with `show.talk = .Some(open_talk(s.role == 1u32, s.link)?)`.
- `online` and `connect` need voice.Mic and voice.Codec, and so do `tick` and `on_reload` in game.blood. `online` needs platform.Audio too, and takes the button for the radio as `radio: bool`. What it does over the link becomes:

      provide { platform.NetOver(s.link) } {
          let Option.Some(t) = show.talk.take() else { return }
          // Whoever polls a link gets all that came over it. `Beside` keeps voice's packets out of what netcode gets.
          provide { voice.Beside(t.v.post()) } {
              if show.host.take() is .Some(h) {
                  be_host(mut s, mut show, mut h)
                  // Who is on which connection, so that nobody can speak as somebody else.
                  let members: Vec<u32> = []
                  h.guests(mut members)
                  for m in members { let _ = t.v.meet(m, h.peer_of(m)) }
                  show.host = .Some(h)
              }
              if show.guest.take() is .Some(g) { be_guest(mut s, mut show, mut g); show.guest = .Some(g) }
          }
          talk(mut t, if radio { .Radio { channel: 1u32 } } else { .Nobody })
          show.talk = .Some(t)
      }

- `on_rewind` ends what is heard: `if show.talk.take() is .Some(t) { t.v.reset_playout(); show.talk = .Some(t) }`. It needs platform.Audio.

## Who is who

A talker is a number that the game gives. With netcode it is the member, and 0 is the host. A guest does not say who it is: the host knows it by its connection, and puts the number into what it passes on.

## The radio

- `Options.channels` on the host says which channels there are; a guest's are not read. `v.tune(channel, true)` listens, to 8 at most.
- One talks at a time (`.Exclusive`). Whoever comes later gets the event `Refused { why: .Busy }`, for a busy tone, and has to press again. `mode: .Mix` lets up to four talk at once and marks each with `Collision`, to play a crackle over.
- A channel is free 500 ms after its talker was last heard of. Nobody has it for longer than `longest_hold_s`, and then others come first.
- `Channel { open: false }` is for those that the host lets in with `v.admit(member, channel, true)`. The host sends nothing of it to anybody else, so it cannot be overheard. Use it for each group that the others may not hear.
- To sound like a radio, give it a bus of its own in the rack (`sausage guide audio`), `[buses.radio]` with parent = "voice", highpass_hz = 350, lowpass_hz = 3200 and some drive, and `radio_bus: bank.bus("radio")?` in the options.

## Those who are near

- `press(.Near)`, and in each tick on the host `v.place(member, mouth)` and `v.ears(member, [head])` for everybody. Whoever is farther than `far_m` is sent nothing.
- On each machine `v.listen([listener])`, one for each pane as for `platform.Audio.set_listeners`, and `v.place(member, mouth)` for those whom it draws: then they are heard from their side, and quieter farther away. To know which member stands where, a guest needs it in the row, such as a `.Uint { bits: 8u32 }`. One without a place is heard in the middle at half.

## What the player wants

  v.mute_mic(true)            Records and sends nothing, whatever is pressed. The system may still show that the microphone is in use
  v.close_mic()               Gives it back to the system, which then shows that too. Opening it again can take a moment
  v.set_mic_gain(1.5)         0 to 4
  v.mute(member, true)        Not played here. set_gain(member, 0.5) for 0 to 2
  v.silence(member, true)     On the host: nobody hears that one
  v.hears(member), v.level(member)     For a sign over a head, and to move a mouth by
  gate_db: .Some(-45)         With the same `press` in every tick: a microphone that is always on. Without headphones it hears the others: a button is better

At most 8 are heard at once (`voices`). When more talk, the radio comes first, then the loudest here; the view says who was left out. They take two of the mixer's eight streams, one for the radio and one for all who are near.

## Under `sausage dev`

- Keep the session in the show, never in the state, and let no rule read it: what was said is not on the tape, so a take would play differently.
- The microphone and the codecs are in the program around the game. A reload that opens the same device goes on with it; one that opens none closes it. The new session and the others find each other within a second; tell it again who is muted and let in.
- A tick that runs again records, sends and plays nothing. A game that stands still, at a trap or in the timeline, records nothing after two seconds.
- `modules.voice_native` in .sausage/dev/state.json tells whether it records, and how many frames were encoded, recovered and guessed.
- With netcode on the link there is nothing else to do. On a link with voice alone poll with `v.hear_alone()` in place of `hear`, and keep a byte in each tick, or the timeline ends where the link was read: `platform.Keeper.keep_tick(link.raw, [1u8])`.

## What people say is theirs

Sound and packets are nowhere but in the buffers of this package and the mixer. `v.inspect()` (JSON) and `v.view().show()` (text) tell who talks, how loud, how long frames wait and what got lost, and neither what was said nor the name of a device. The host hears what it passes on, and direct links (ENet) are not encrypted; Steam's relay is.

## When it ships

- `licenses/opus.txt` is then among the licences beside the program (`sausage guide licenses`).
- macOS lets a program record only from a bundle whose Info.plist has `NSMicrophoneUsageDescription`, and asks the player at `open_mic`. Without it the system ends the program.
- `bitrate_bps` is 20000. Below that Opus soon has no room to repeat a frame in the next one: at 16000 every lost packet is a guess, with 10 % loss expected.

## Tests

`voice.MicProbe(box)` is a microphone that says what the test tells it (`MicProbeState.say`), and `voice.PcmCodec(box)` a codec that keeps the shape of the sound. Over `netlab.Network.new(nodes, seed, voice.CHANNELS)` they play a whole session on a bad line without any device: packages/voice/src/room_tests.blood is one to start from.
