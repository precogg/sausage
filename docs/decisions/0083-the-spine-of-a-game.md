# ADR 0083: The Spine of a Game: One Way to Put the Parts Together

- **Date:** 2026-12-25
- **Status:** Accepted
- **Amended by:** [ADR 0114](0114-web-stack.md) (allows preset-specific host entry templates sharing one gameplay spine)
- **Builds on:** [ADR 0008](0008-build-run-dev.md), [ADR 0043](0043-show-and-data-assets.md), [ADR 0077](0077-events-that-every-reader-hears-once.md), [ADR 0078](0078-a-state-machine-and-a-grid-for-neighbours.md)

## Context

The engine has `time.ClockTree`, `input.SeatManager`, `options`, `save`, `camera.CameraRig`, `fx.Player`, `sfx.Bank`, `time.Machine` and `world.Events`, each tested alone. Nothing showed them together. A new game had to find out what goes in the state and what in the show, in which order a tick calls them, and what has to be made again after a reload. The errors are quiet ones: a sound that plays twice after a rewind, options that a loop does not take back.

## Decision

**One way to put them together, in three places that a test compares.**

| Place | What it is |
|---|---|
| `packages/cli/templates/game` | What `sausage new` copies: title, round, pause, results, options, a save |
| `examples/fireflies` | A bigger game for four pads on the same files |
| `sausage guide spine` | Who owns what, the order of a tick, what crosses a reload, where to add things |

`game/src/{state,spine,menu}.blood` and `app/src/` do not know what the game is about, so the example has the template's own. `templates/spine.txt` lists these files, `bun tools/spine_files.ts` copies them, and `packages/cli/src/spine_tests.blood` fails when one differs, or when a line of code in the guide is not in the template in that order.

**Who owns what.**

- The state has the clocks, seats, page, round, camera rig, the options as text, the record, and the event log *with the show's place in it*.
- The show has `fx.Player`, `fx.Stage` (with the `sfx.Bank`), the options as read, the UI and the asset ids. It follows the state; `on_reload` and `on_rewind` make it do so again.
- The host has the window and the files. Only `app/src/keep.blood` knows the disk.

**The cursor is in the state.** `examples/dev_proof -- --spine` measures both ways in a running `sausage dev`:

| | Cursor in the state | Cursor in the show |
|---|---|---|
| A reload while a fact waits: same layout, a new field, a new kind of fact | heard once | missed |
| F8 to an earlier tick and on from there | heard again, once | the waiting one is missed |
| The passes of a loop | once in each, and all passes end the same | not measured |

**What had to be added, as it would have been boilerplate in each game:**

- `fx.Player.load(file, tick_hz, stage)` reads an effect with the particles, pictures, meshes, cues, clips and synths that it names, each once. What is wrong is in `Player.problems()`, and the rest plays.
- `sdl3.OptionFile(folder)` is `platform.OptionStore` over `options.toml`. ragball had its own.
- `options_ui.PanelOptions.instant` and `update_now`: an options page without Apply and Revert.
- `world.EventCursor.new()`. The documented `EventCursor {}` did not compile outside of `packages/world`, because its fields are private.

## Rejected

- **A package `spine` that calls the game.** It would need a callback or a trait for each step, hide the order, and be in the way of the first game that differs. The order is 40 lines that a game can read and change.
- **A template that only moves a box, with the rest in the guide.** That was the old one. Text that nothing compiles goes stale.
- **The example made by the template at build time.** Nobody could read it in the repository.
- **Options as a typed struct in the state.** The layers would have to be made from it again, and what the player never changed could not be told from what they chose. The text says only what they chose.
- **`save` from the tick.** A rewind would write files, and `sausage dev` would change the player's record.

## Limits

- **Shake and hitstop come back from the show into the state,** in the tick that a fact is told. Entries of an effect with `at` later than 0 are lost by a rewind into its middle, so those with shake or hitstop belong at 0.
- **`sausage dev` has no option or save files.** The state keeps both for as long as it runs.
- **One fact log for one round.** A game over a network tells its facts on the host's tick; that is `packages/netcode`'s to decide.
