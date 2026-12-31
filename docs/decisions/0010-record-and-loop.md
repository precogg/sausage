# ADR 0010: Record and Loop

- **Date:** 2026-12-23
- **Status:** Accepted
- **Refines:** [ADR 0008](0008-build-run-dev.md), [ADR 0009](0009-physics-snapshots.md)
- **Amended by:** [ADR 0115](0115-held-world-inspection.md) (a reload while held under F8 defers automatic loop restart until live resume and answers `loop wait` with `loop.held`)

## Context
To tune a jump, you make the same jump after every edit, and it is never quite the same. With a checkpoint and the input of each tick after it, the game can make that jump again by itself.

## Use
In `sausage dev`, F5 records, F5 again repeats, and F5 stops. From another terminal, for scripts and agents: `sausage loop record`, `play` and `stop`. `play` after `stop` repeats the last recording. A red dot shows while recording; a blue bar along the bottom shows how far the repeat is.

## Decision
1. **A tape is a checkpoint and one `InputFrame` per tick.** It lives in the runner (`packages/runner/src/tape.blood`). The game does not know about it.
2. **A good reload starts the loop again from its beginning,** so the whole moment shows the new code. The checkpoint is made anew: the recorded state crosses into the build as in a reload, `on_reload` runs once, and later passes start from the result.
3. **Every pass is compared with the one before.** The state and the physics snapshot at the end are hashed. The first pass is compared with the recording, unless there was a reload in between. A difference without an edit means that the game reads something outside its state, and `sausage dev` says so.
4. **A reload while recording goes into the recording.** After a trap the game goes back to its last checkpoint, and so does the tape. A recording that ends in a trap repeats the trap until the code is fixed.
5. **`sausage loop` leaves a request in `.sausage/dev/loop`,** and `sausage dev` its answer in `.sausage/dev/answers/`. When the state file stands still for 10 seconds, nobody plays: `loop.nobody_plays`.
6. **A recording stops at 10 minutes** and starts to repeat.

## Events
Both have `tape`: `mode` (`Off`, `Recording`, `Looping`), `ticks`, `at` and `passes`.

- `loop`: the mode changed, or a reload started the loop again.
- `looped`: a pass ended. `same` is true, false, or null when there is nothing to compare with. `end` is the state there, left out when a later pass has `same` true. So after an edit, the first `looped` shows an agent what the edit did to the same moment.

A refused command gives a `diagnostic` event: `loop.nothing_recorded` for `play` without a recording, `loop.game_stopped` for `record` after a trap.

## Checks
- `examples/dev_proof`: a loop ends every time where the recording did, after an edit the same second plays under the new code, and a recording that ended in a trap repeats the trap at the same tick.
- `packages/runner/src/runner_tests.blood`: what a tape keeps across a reload and a trap.
- By hand, with key presses in a virtual window: F5, a run and a jump, and both indicators; a trap inside the loop and its fix; and a game that reads a counter outside its state, which is reported as `same: false`.

## Limits
- **A tape from F5 is lost when `sausage dev` ends.** One from `sausage ask` is kept, see [ADR 0011](0011-ask-the-player.md). `sausage loop run` plays a take as a test, see [ADR 0084](0084-headless-replay.md).
- **Only in real time.** `sausage loop run` plays a take at full speed, without pictures ([ADR 0084](0084-headless-replay.md)).
- **What is outside the state and the physics world does not go back.** Assets and render targets stay as they are.
- **F5 belongs to `sausage dev`,** and a gamepad has no button for it.
