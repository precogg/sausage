# ADR 0072: A Game That Seats Its Own Pads, the Same Under `sausage dev` as in the Program That Ships

- **Date:** 2026-12-24
- **Status:** Accepted
- **Builds on:** [ADR 0008](0008-build-run-dev.md), [ADR 0026](0026-controller-disconnect-ux.md), [ADR 0033](0033-sdl3-input-and-os-wrappers.md), [ADR 0057](0057-dev-request-and-reply.md), [ADR 0058](0058-game-key-bindings-pad-makers-and-key-labels.md)

## Context

A game with an `input.SeatManager` seats its pads itself in `app/`: `sdl3.Session.set_auto_seats(false)`, `poll_raw_pads`,
`SeatManager.step(raw, keys, dt)` before the tick, and `set_rumble_pads` after it. Under `sausage dev` the runner always
gave the game frames that the window had seated already, slot by slot. So in dev:

- a seat whose pad was pulled out never looked absent;
- a spare pad took a lost seat;
- two pads plugged back in the other order swapped players;
- rumble went where the window's seats were, not the game's.

The game could not fix this from its side. `sausage dev` owns the window and the clock, and a tick runs again whenever
the DVR, a loop, a take, a crash take or a request goes through it. What a seating remembers must therefore come back with
the ticks.

## Decision

### 1. A function named in the manifest

```toml
[targets]
seat = "game.seat"        # or just "seat", a function of the game package
```

```blood
pub fn seat(mut s: State, pads: [platform.RawPadState; 8], keys: platform.InputFrame) -> platform.Seated

pub struct Seated { frame: InputFrame, rumble_pads: [u32; 4] }   // packages/platform
```

- `State` is the state that `[targets] state` names. The seating's memory, such as an `input.SeatManager`, lives in it.
  `SeatManager` packs, encodes and crosses a reload already (`view.blood`). Checkpoints, the DVR, takes, rewinds, requests and
  reloads therefore carry who sits where, as they carry everything else in the state.
- `keys` is the frame of the tick with the keyboard and the mouse alone in `seats[0]`. `pads` are the raw pads of the tick.
  The function returns the frame that `tick` gets, and the pad that each seat's rumble goes to (`SeatManager.rumble_pads()`).
- The function gets the state and nothing else: no device, no renderer, no sound. It runs again with every tick that runs
  again, and must make the same seats of the same pads.
- **A game that says nothing keeps today's seats exactly.** The window seats the pads, nothing of them is kept, and takes
  look as before.
- The name is checked as `request` is ([ADR 0057](0057-dev-request-and-reply.md)): `project.bad_value` at `targets.seat`
  for anything that is not `package.function`, and `schema.unknown_field` with `did_you_mean` for a misspelt key.

**Rejected: a raw-pads service** (`platform.Input.raw_pads()` for the game to call). The runner could not know before the
first tick whether to leave the pads out of the frame. Every caller would need the service, also tests and tools. The
seating's memory would still have to live somewhere that comes back with the ticks. **Rejected: memory held by the engine**
(a box beside the state). It would need its own place in host checkpoints, takes and reloads, which the state already has.

### 2. The program that ships calls the same function

```blood
screen.set_auto_seats(false)
let polls = platform.PadPolls.new()
loop {
    input = input.followed_by(screen.poll_after(input))
    let raw = [platform.RawPadState {}; 8]
    let _ = screen.poll_raw_pads(mut raw)
    polls.add(raw)                                   // every poll: a press shorter than a tick still counts in one
    for _ in 0..clock.advance(dt) {
        let seated = game.seat(mut state, polls.pads, input)
        screen.set_rumble_pads(seated.rumble_pads)
        game.tick(mut state, seated.frame)
        input = input.after_tick()
        polls.after_tick()
    }
}
```

`platform.PadPolls` is what the game's own loop used to do. It keeps the last poll, and ORs in every button pressed on the
same pad (by `device_id`) since the last tick. `sausage dev` uses the same helper. Nothing links into `app/` beyond the
game's own function and `packages/input`.

### 3. Under `sausage dev`

- **The glue** (`.sausage/dev/glue`) calls `guest.Table.own_seats()` before `on_reload`. Before each `tick` it asks for the
  tick's pads (`raw_pads`), calls the function, and hands the result back (`seated`). The guest table grew three entries,
  `SAUSAGE_API_VERSION` 28.
- **A build that seats its pads** takes them from the window: `sdl3.Raw.seat_pads(window, 0)`. A build that stops seating
  gives them back and resets rumble. This happens when a build takes over. A refused build leaves the setting as it was,
  as with keys ([ADR 0058](0058-game-key-bindings-pad-makers-and-key-labels.md)).
- **The first tick of a build that takes over** runs inside `host.Session.reload`, after its `on_reload` said whether it
  seats its pads, and before the window knows. Its first poll (`poll` or `raw_pads`) therefore makes its input then
  (`runner.prepare_candidate`):
  - the pads come from the window as they are now, also at the start and when a pad came back just before;
  - a build that seats its pads gets the keyboard's own seat on seat 0 and no other (`sdl3.Session.keys_seat`), also
    when the build before it had the window seat them;
  - a build that does not gets the pads seated as the window seats them from then on: the one that came first on seat 0.
  When the game plays a tick of the timeline again, the first tick has the pads of that tick instead.
- **What a tick says of its seats counts once the tick ran.** The `seated` entry only stages the frame and the rumble
  pads. They become the game's after the tick (`runner.commit_seating`), and only then does rumble move, and only then do the pads feel the motors the tick asked for (`runner.feel`), so that a seat that changed hands shakes its new pad and not the one before. A tick that traps
  says nothing. A refused build, and a request that is undone, put the seats and the rumble back as they were.
- **Every takeover of [ADR 0071](0071-each-load-its-own-across-reloads.md)** keeps the seats in `Play.taking_over` and puts
  them back in `Play.took_over` when it did not take over, with the keys and the assets: a new build, `on_reload` again for
  an asset in a new instance, and a rewind into a new instance. Its `on_reload` says again whether it seats its pads. The
  seating's memory is in the state, which each of them keeps, so the seats and a held pad stay.
- **What is kept.** Each tick keeps its keys-only frame and its raw pads (`runner.Pads { raw, pads }`) in the DVR, a
  recording, a take and a crash take. When a tick runs again, the glue gives the function those pads, so the seats come
  out the same.
  - A take's `input` entries have an optional `pads` list: the slots up to the last with a pad.
  - Ticks whose frame and pads do not change are one entry, as before. With steady pads a take grows by one entry for
    each plug, unplug or press, with about 170 bytes of JSON for each pad in it.
  - Sticks that move on every tick make one entry per tick, as they did with the window's seats, but each entry now
    carries the raw pads as well.
  - The take version stays 1.
  - A take's pads are checked when it is read: a plugged pad has a `device_id` that is not 0 and that no other pad of the
    tick has, the family of a pad, and sticks from -1 to 1. Else `loop.bad_take`, with `field` such as
    `input[3].pads[1].move_x`.
  - The DVR keeps what the seating made of each tick too. When the game goes to a tick without running it (a checkpoint
    of that tick, the end of saving a take, going on after a pause), its frame, its pads and its seats are those of that
    tick. A build that takes over next starts from them.
- **Old takes, and a build without seating.** A take from before has no pads. Its ticks give the glue nothing to seat
  (`raw_pads` returns 0), and the game plays the frames as they were seated. A tick with pads that a build without a
  seating function runs again gets them as `input.default_frame` seats them.
- **Pads between ticks** go through `platform.PadPolls`, as in `app/`. A press made while the game stands still on the
  timeline does not reach the next tick, also when the game goes on in a frame that runs no tick.
- **A game that does not seat its pads pays nothing for them.** The runner polls the window's pads only for a build that
  seats them, also in the frame in which such a build takes over. The DVR and a recording keep pads only from the first
  tick that has some. A test with `@budget(max_heap_allocs: 0)` holds the tick of such a game to it.
- **`sausage request --step`** runs its ticks with the pads of the newest tick, at rest (`platform.pads_at_rest`). Nobody
  plugs anything in or out, and nobody presses anything.
- **Rumble** goes to the pads that the last tick's seating named, through `sdl3.Raw.rumble_pads`. Ticks that run again (the
  timeline, every tick of a loop from its first, a take being saved or exported) do not move it, and their motors are not
  felt. They tell of pads of the past, and the pads that are in now keep their rumble. Neither are those of a build that
  is refused.
- **A reload** keeps the state, and with it the seating's memory. A changed seating function goes on from it. Nobody loses
  a seat to a new build, a trap and its fix, or a refused build.
- **The runner's own controls** (F1 to F12, the timeline, the tape strip) are the window's keys and mouse. They do not go
  through the game's seating.

### 4. Pads without hardware: `sausage pad`

```sh
sausage pad plug 2 [xbox|playstation|nintendo|steamdeck|generic]
sausage pad hold 2 south start move-left     # until told again; `sausage pad hold 2` lets go
sausage pad tap 2 east                       # down for one poll: one tick has it
sausage pad unplug 2
sausage pad                                  # the pads section of state.json
```

The runner takes `{"cmd":"pad","message":"plug"|"unplug"|"hold"|"tap","id":N,"family":F,"buttons":[...],"request":R}` on
stdin, and `sausage pad` sends it through the request files as `sausage loop` does. The runner's answer names the request
`R`, so two `sausage pad` that wait at once each get their own.

- A tap presses the buttons on top of what the pad holds. For a game that seats its pads, the runner polls the pads, lets
  go, and polls them again before the next tick: that tick has the press, as a press shorter than a tick in `app/`, and
  the next does not. For the window's seats the tap lasts one poll of the window.

- The pads are SDL virtual pads (`sdl3.Session.attach_pad_with_identity`). The window takes them for real ones, so they
  are seated, recorded and shaken as real ones are. With `--headless` there are only these.
- Pad N always has the fingerprint `0x5341_5553_4147_4500 + N`. Pad N plugged in again is the pad that was lost.
- Refusals are `core.Diagnostic`s:
  - `pad.unknown_action`, `pad.bad_number`, `pad.unknown_family` and `pad.unknown_button`, with `did_you_mean`;
  - `pad.plugged_already`, `pad.not_plugged` and `pad.nothing_to_tap`;
  - `cli.bad_pad` before anything is sent.
- Buttons are named by where they sit (`south` … `right`, `l1` … `r3`, `select`, `start`), by an Xbox pad's letters, or
  as sticks pushed all the way (`move-left`, `look-up`, …).
- So an agent can play "P2's pad goes out and comes back" on a running `sausage dev`: `sausage pad unplug 2`, then
  `sausage pad plug 2`.

### 5. What state.json says

`.sausage/dev/state.json` has a `pads` section:

- `seated_by`: `"game"` or `"window"`;
- `given`: `"live"`, or `"again"` for a tick that ran again;
- `live`: the pads as the window has them now;
- `tick`: the pads as the last tick was given them;
- `seats`: for each seat, whether it plays, its maker, its rumble pad and that pad's `sausage pad` number;
- `injected`: what `sausage pad` plugged in.

Why a seat is as it is (lost, waiting, banner) is in the game's own state, in its `SeatManager`.

### 6. Rings

- `packages/platform` (Ring 1) holds `Seated`, `PadPolls` and `pads_at_rest`.
- `packages/input` (Ring 1) gains `SeatManager.rumble_pads`.
- The table entries are batched `@repr(C)` slices, one call each per tick. They are in the dev-only Ring 2 `guest` and
  `runner`. The runner now depends on `input` for `default_frame`.

### 7. Saves of a game that ships

The seating's memory is in the state so that `sausage dev` carries it with every tick. A game that ships may also save and
load its state, and that is another matter. A `SeatManager` knows pads by `device_id`, which the system gives anew in
every run. A save that brings it back would make the seats wait for pads of another run, or take a pad of this run that
has the same number for the one that was lost.

- So a game keeps the seating out of what it saves. The game that asked for this does so on purpose: its state has the
  match and the couch apart, `State { match: Match, couch: input.SeatManager }`, and a save holds `match` alone. Loading a
  save puts back the match and keeps the seats of the pads that are in.
- A game that saves all of its state puts a new seating in after a load:
  `s.seats = input.SeatManager.new(s.seats.policy())`. Every pad is then seated anew at the next tick.
- `sausage dev` keeps the whole state across reloads and rewinds, which is right there: it is the same run, with the same
  `device_id`s.

## How a game with its own `SeatManager` moves over

1. Put the `SeatManager` in the state that `sausage dev` keeps (`[targets] state`), not beside it.
2. Write the seating as one function of that state, `fn seat(mut s, pads, keys) -> platform.Seated`. Name it under
   `[targets] seat` in `sausage.toml`.
3. In `app/`, call that function before each tick with `PadPolls.pads`, call `set_rumble_pads(seated.rumble_pads)`, and
   give `tick` `seated.frame`. Drop the game's own poll accumulation for `platform.PadPolls`.
4. Remove any dev-only workaround that seats pads in the dev state. Use `sausage pad` in tests and with agents.
5. If the game saves its state, keep the `SeatManager` out of the save, or put a new one in after a load (section 7).

## Limits

- The function has no devices. A seating that wants to show a prompt does so from the state, in `draw`.
- `PadPolls` ORs buttons only. A stick flicked and let go between two polls is not seen, as before.
- A take of a game that seats its pads cannot be played by a build of a game that does not. That build gets the pads by
  `input.default_frame`, which seats them slot by slot.
- Virtual pads leave with the runner. A crash of the runner leaves none behind, but also keeps none.

## Consequences

- Dev and ship seat the pads with the same code, from the same raw pads. Unplug, reclaim, spare pads and swapped returns
  behave in dev as `input.SeatManager` says.
- Every replay is true to the seats as they were, and a game's tests can drive plug and unplug without hardware.
- Takes of games that seat their pads are somewhat bigger, and only while pads change.
