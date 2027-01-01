# The Spine: How a Whole Game Goes Together

`sausage new` makes a small game that is whole: a title, a round, a pause, results, options and a save. Its spine is game/src/{state,spine,menu}.blood and app/src/{main,keep}.blood. Another game writes sim/, game/src/show.blood and assets/ anew and keeps the rest. examples/fireflies in the engine is a bigger one, for four pads, on the same files.

## Choose the hosts

`sausage new orchard` and `sausage new orchard --preset blood` make the same desktop game, shipping without C or C++ archives and needing no build_deps.ts. Its app/ uses desktop_io for files, window_bgpu for the window, gpu_bgpu for graphics, box3d for physics and audio_baudio with audio_baudio_native for sound.

`sausage new orchard --preset sdl-jolt` uses sdl3 for the window and graphics, jolt for physics and audio for the mixer. An installed release brings those archives; in a checkout run `bun tools/build_deps.ts` once.

A preset writes dependencies and providers you can change. For desktop gamepads, haptics or IME without switching renderers or physics, swap window_bgpu for sdl3 in window-only mode and keep gpu_bgpu. That choice needs SDL. The human and human_nav packages require jolt.

Either preset takes --web. `sausage new orchard --web` adds a browser target beside the default pure-Blood desktop game. Both app/ and web_app/ call the same game.seat, game.tick and game.draw. Change the rules once in sim/. --android adds an app for phones in android_app/ in the same way: a call that comes in pauses the round, and Back leaves from the title. See `sausage guide ship` for the linker and how to run each target.

## Who owns what

- The state, game.GameState, has all that a tick decides by. It is carried through a reload, saved in checkpoints and turned back by a rewind:

  pub clocks: time.ClockTree = time.ClockTree.new()
  pub fingers: platform.Fingers = platform.Fingers.new()
  pub pad: input.TouchPad = input.TouchPad.new()
  pub seats: input.SeatManager = input.SeatManager.new(input.DisconnectPolicy {})
  pub phase: time.Machine<Phase> = time.Machine { current: .Title, previous: .Title }
  pub round: sim.Round = sim.Round {}
  pub events: world.Events<sim.Fact> = world.Events.new<sim.Fact>(EVENTS)
  pub told: world.EventCursor = world.EventCursor.new()
  pub rig: camera.CameraRig = camera.CameraRig.new()
  pub options: str = ""
  pub record: Record = Record {}

- The show, game.GameShow, has what is only seen, heard and felt. Nothing in it may decide what a tick does to the state:

  pub player: fx.Player = fx.Player.new()
  pub stage: fx.Stage = fx.Stage.new(1u64)
  pub options: options.Session<Options> = options.Session.new<Options>(options.Layers {})
  pub view: ui.View<options_ui.Msg> = ui.View { ctx: ui.Context.new<options_ui.Msg>(256, 4096) }

- In it, show.stage.sfx is the sfx.Bank and show.stage.vfx the particles.
- The host has the window, the GPU, the mixer, the pads and the disk. When the game ships that is app/; else it is `sausage dev`, which has no files of the player's.

sim/ knows the rules and nothing of the rest: Round.step gets wishes and a step of time, and tells facts.

## The order

on_reload(state, show), at the start and after each reload: ask for fingers, make room in the event log, stop what the last show played, load, read the camera, follow the options.

  platform.Input.take_touches(true)
  s.events.reserve(EVENTS)
  platform.Audio.stop_all(0.05f32)
  show.load_set()
  if s.rig.vcams.contains(s.view) { s.rig.set(s.view, v)? } else { s.view = s.rig.add(v)? }
  show.follow(s)

seat(state, pads, keys), before each tick: the fingers of this tick, the pad on the glass, and then SeatManager says which pad is which player. Name it in sausage.toml: seat = "game.seat".

  s.fingers.step(keys.touch, DT.to_secs())
  s.glass = s.pad.step(mut s.fingers, keys, PAD, s.seats.family(0u32))
  let r = s.seats.step(pads, keys, DT, s.glass)

While the prompt for a lost pad stops the game, the frame has what everybody presses for that prompt, and nothing for the round. The prompt is a page in menu.blood.

tick(state, show, input), 60 times a second:

  s.events.begin_tick()
  s.seats.set_world_paused(mut s.clocks, s.phase.current == .Pause)
  s.seats.apply_to_clocks(mut s.clocks)
  s.clocks.step(DT)
  s.phase.tick(s.clocks.step_of(.REAL))
  s.press(mut show, input)
  s.round.step(s.wishes(input), s.clocks.step_of(.WORLD).dt, mut s.events)
  aim(mut s)
  s.rig.step(s.clocks, show.shake())
  show.tell(mut s)
  trace(s)
  s.fingers.tell()

- Time comes first, so that all in a tick have the same. Menus and pages go by .REAL, the round by .WORLD: a pause, a lost pad and a hitstop stop the world, and the menu goes on.
- Pages before rules: the press that starts a round is not also a jump. `Menu.spent` sees to it.
- The camera after what it looks at, and the show last, when all is decided.
- `trace`, in show.blood, says who chose what in this tick and why, to whoever asks `sausage dvr timeline` (topic dvr). The rules stay out of it: they keep a time.Machine, and `changed` says when there is something to tell. It changes nothing.

In show.tell, what goes on is moved on first, and then what begins now begins, or a new effect would lose its first tick:

  show.player.step(mut show.stage, mut s.clocks)
  let news = s.events.read(mut s.told)
  for i in news.from..news.to { hear(show.set, s.events.at(i), mut show.player, mut show.stage, mut s.clocks) }

draw(state, show, view), once a frame, any number of times for a tick: particles, HUD, menu, pad, scene. It changes nothing that a tick reads.

## Fingers

A touch screen plays the round without a word in sim/: `PAD`, in show.blood, has a stick, a button that jumps and one for the pause, and they press into seat 0 as the keys do. Change it there for other buttons, or for a camera under the right thumb: `sausage guide input`. It is only there in a round:

  s.pad.on = s.phase.current == .Play && !s.seats.prompt_model().blocking

A gamepad or a key takes it off the glass, and a finger brings it back. What players want of it, such as its size, is input's and options' TouchOptions, which the template leaves out.

The one view has number 1. `press` gives it the fingers and takes them back:

  show.view.take_fingers(s.fingers, MENUS)
  s.fingers = show.view.ctx.fingers

`draw` only shows them:

  show.view.show_fingers(s.fingers, MENUS)

Buttons are 48 points high where there is a touch screen. The menus lie over the pad. Whoever calls on_reload provides platform.Input: in tests/ that is platform.InputProbe. All this works on a phone, in a browser and as an app for Android; with SDL no finger comes yet.

## What crosses a reload, and what is made again

- Crosses: the whole state. A new field starts at its default, so every field has one. That includes facts not told yet and how far they were told.
- Made again: the show, with every asset, effect, sound, option and menu page. on_reload has to make all of it from the state and assets/, and may keep nothing of its own.
- Sounds and particles under way end with the old show. A fact is not told again for it.
- After a rewind (F8, or a loop that starts again) the same show gets on_rewind. It throws away what was under way and follows the state again:

  show.player.clear(mut show.stage)
  show.follow(s)

## Facts are heard once

The rules emit, and only the show knows what a fact looks and sounds like:

  .Jumped { at } => (set.jump, fx.FxContext.at(at)),

The reader's place, `told`, is in the state beside the log. So it crosses a reload, and a fact is heard once and not twice; and it goes back in a rewind, so what is played again is heard again, once in each pass. A cursor in the show would be new after each reload and miss what waits just then. Use one there only for a reader that may miss something, and set it to s.events.cursor() in on_rewind.

A HUD that needs what happened, such as a flash on a point, reads with a cursor of its own.

## The two things that come back from the show

Shake goes to the camera, which is the state's, and an effect's hitstop goes to the clocks:

  let _ = s.rig.add_trauma(show.stage.trauma[0].level)

In the tick that a fact is told, both come out the same in every pass of a loop. Entries of an effect with `at` later than 0 are not safe for it: a rewind into the middle of an effect does not have them. Keep shake and hitstop at the start of an effect, and what changes the rules in sim/.

## Options and the save

- The state has the player's options as text, as options.toml has them, and `GameShow.follow` reads them when the text differs. A rewind or a reload that brings other options needs nothing more. An option counts as soon as it is changed. Your own are fields of `Options`; the volumes and the like are there already.
- What is about the window, such as fullscreen, belongs to app/.
- app/src/keep.blood alone knows files: Keeper.open reads before on_reload, and Keeper.follow writes when the text or the record differ from what the disk has.

  let keeper = Keeper.open(mut state)
  game.on_reload(mut state, mut show)
  game.tick(mut state, mut show, seated.frame)
  keeper.follow(state, (std.sys.Clock.wall().ns / 1_000_000i64).to_u64(), spent)

- A new field of Record needs only a default. When one changes its meaning, raise current_version and turn the old text into the new in migrate; both are in state.blood.
- `Record` changes once, in end_round, so the disk is written at the end of a round and not in each tick.

## Where to put it

- A rule, or anything that happened: sim/, as a field of Round or a kind of Fact. Test it there.
- What it looks and sounds like: an .fx.toml in assets/, a line in load_set and one in hear. fx.Player.load brings the particles, sounds and rumble that the file names.
- Another page: a name in Phase, what it lists in menu.blood, and what a tick does on it in spine.blood.
- Something that only the shipped game needs: app/.

More: sausage guide hotreload, request, audio, assets, looks, ui.
