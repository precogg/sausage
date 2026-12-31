# ADR 0084: A Recorded Take Is a Test (`sausage loop run`, `tape diff`, `test --max-allocs`)

- **Date:** 2026-12-25
- **Status:** Accepted
- **Extends:** [ADR 0010](0010-record-and-loop.md) (record and loop), [ADR 0020](0020-live-timeline-and-rolling-dvr.md) (takes and their files)

## Context

A take has all that is needed to play a few seconds again: the state at its start, and the input of every tick. Until now only `sausage dev` could play one, in real time and with a GPU, and what came of it was for a person to look at. `sausage tape timeline --diff` compares what the game told of, and not its state. An agent or a CI job could not ask: does the game still do what it did?

## Decision

### 1. `sausage loop run TAKE [--headless] [--out DIR]`

It cooks and builds the game as it is now, plays the take once at full speed, and compares the state after every tick with the recorded one.

- **It never opens a window, a GPU device or an audio device.** `--headless` is accepted and changes nothing. The runner has a mode for it (`--replay`): `sdl3.Session.open_without_gpu`, the GPU that only counts (`gpu.Probe`) behind the real renderer, and the mixer without a device, whose clock is the ticks. Assets are still read and checked by the renderer. Nothing is drawn, so `draw` does not run.
- The ticks are those of `sausage dev`: the runner's own `Play.tick`, with the pads, seats and requests of the take, and `on_reload` at its start, as after new code.
- The pass is written as a take of its own to `.sausage/dev/replay`, or to `--out`, which must not hold a take yet.
- **Exit code** 0 when it plays as recorded, 1 when it goes another way or cannot be built or compared, 2 for wrong arguments, 4 for a trap. `--json` prints one object with a `diagnostic` and the whole comparison.

### 2. `sausage tape diff A B`

It names the first tick in which two takes are not the same, and the fields that differ in it, the first of the state first: `actors[3].pos.x: 32.0 → 33.0`. Exit code 1 when they differ. It also says where the input or the requests begin to differ. What cannot be compared is said in a note, and the rest is compared: takes of two games, of other lengths, from other start ticks, or with other layouts of the state. A field that only one of two layouts has is named and is no difference.

**The comparison is exact.** Values are compared as JSON wrote them, so a `u64` keeps all its digits. There is no tolerance: the same build and input give the same bits, and a tolerance would only move the tick that is named to a later one.

`observe.diff_states(a, b, most)` is the comparison of two states, and `observe.diff_takes` that of two takes. Both are pure functions over text, for other tools too.

### 3. Every tick is looked at

`trace.jsonl` has the state every 6 ticks, which cannot name a tick. A take now also has `states.jsonl`, with the state after every tick. `trace.jsonl` stays as it was.

- While somebody plays, that is so for states of up to 64 KiB of JSON. A look at one of 29 KB took about 0.1 ms. `sausage dvr export` runs through the ticks again, so there it is so for every size.
- 64 MiB of such states are kept for a take. After that there are those of the trace alone.
- Where a state is missing in one of the two, the answer names the ticks between which it began, and not one tick.
- A crash take has states only where the DVR had a checkpoint. If it has none after its start, `loop run` is content when the take plays to its end.

`take.json` also has the name of its `game`. Takes from before have none, and play as before. When some optional packs were not there, or mods were, it names them in `packs`, and a game with others refuses it ([ADR 0089, slice 4](0089-content-packs-vfs-and-streaming.md#as-built-slice-4)).

### 4. What `on_reload` does at the start

A new process has to run `on_reload`, and that hands out ids of assets and bodies anew. So in `loop run`, and only there, a whole number that is not 0 on either side and that differs at the start is taken for an id: it is no difference as long as both sides keep the value they started with. The output counts them.

Anything else that `on_reload` changes makes the start another one, and the ticks after it cannot be compared (`loop.other_start`). ~~That is so for a take from the middle of `games/ragball`, whose `on_reload` turns two cameras back.~~ The pass that was just written starts with what `on_reload` leaves, so it is the recording to keep: `sausage loop run TAKE --out tests/takes/jump`, and from then on `sausage loop run tests/takes/jump`.

**Bodies made anew are another start too, and there the kept pass does not help** (found 2026-12-26). `games/ragball` removed its arena and added it again in each `on_reload`. The state showed only new ids, but physics solves contacts in the order of the ids, and new bodies lack the pushes of the last step. The replay parted from the recording in its first tick, and a replay of that pass parted again. So:

- `on_reload` keeps the bodies whose description is the same, as `ScenePhysics.take` does. `games/ragball` now does so, leaves its cameras where they are, and its takes play as recorded without a pass in between.
- The runner compares the physics world that `on_reload` left with that of the take, to the byte. When they differ and a tick does too, that is `loop.other_start`, with this cause. When all ticks are the same, a note says it.

### 5. `sausage test --max-allocs N [--take TAKE] [--warmup TICKS]`

After the tests have passed, the game is played in the same runner, and no measured tick may allocate more than `N` times on the heap.

- **What is counted:** the heap allocations of the thread that runs the game, in the game's library, from the beginning to the end of a tick. That is `tick`, the seating before it, and the guest side of the services they call. It is the figure of the channel `allocs`, from `std.perf.heap_allocs`.
- **What is not:** `draw`, `on_reload`, other threads, and what the engine does on the other side of the table (physics, renderer, mixer). Those have their own `@budget` tests.
- **Which ticks:** 240 with nothing pressed, from the game's first state, or those of `--take`. The first 60 are the warm-up (`--warmup`) and do not count.
- **Which build:** the one `sausage dev` plays. A release build may allocate less.
- Only the channel `allocs` records, as other telemetry is not in the shipped game.
- A tick whose count is missing fails the gate (`test.not_counted`), as does a take with no tick left after the warm-up. The diagnostic names the worst tick, its count, by how much it is over, how many ticks are, and the first.

`@budget(max_heap_allocs:)` cannot do this: its number is part of the code, and it traps at the allocation that is too many instead of telling a count. It is the tool for finding that allocation, and the diagnostic says so.

## Rejected

- **A verb of its own.** `loop run` is one pass of what `loop play` repeats.
- **The headless mode there was.** It opens a GPU device to draw into, which a CI machine may not have.
- **Hashes instead of states.** They name the tick and not the field.
- **Ids by the name of a field, or a list of fields to leave out.** The engine does not know what a game calls them, and each game would have to keep the list.
- **To skip `on_reload`.** The process has no assets and no colliders then.
- **To compare on after another start.** All that follows from it would be told as differences of the new code.

## Limits

- An id that `on_reload` handed out anew and that the game then copies to another field is a difference there. A pass that was kept as the recording gets the same asset ids each time.
- A number that is no id, and that `on_reload` changes to another one, is taken for one while neither side changes it.
- Bodies and sounds are compared only as far as the state tells of them. NaN and infinity have no text in JSON.
- What a tick reads from outside its input is not on the tape: the clock, files, sockets, the host, a load that ends when it ends. A game that depends on these diverges, and rightly so.
- Another processor or compiler may round otherwise. A recording is for the platform it was made on.

## Checks

`packages/observe/src/state_diff_tests.blood` and `take_diff_tests.blood`, `packages/runner/src/replay_tests.blood`, which plays without a GPU, `packages/cli/src/replay_tests.blood`, and `blood run examples/dev_proof -- --replay` for all of it with a real game (`dev-proof-replay` in `compat/checks.toml`).
