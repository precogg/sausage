# ADR 0043: The Show, and the Text Files of Effects

- **Date:** 2026-12-23
- **Status:** Accepted
- **Refines:** [ADR 0008](0008-build-run-dev.md), [ADR 0017](0017-asset-files.md), [ADR 0021](0021-sound-cues-and-synth.md), [ADR 0022](0022-vfx-particles-trails-decals.md), [ADR 0023](0023-haptics-and-effect-bundles.md)

## Context
`fx.Player`, `fx.Stage`, `vfx.World` and `sfx.Bank` are only seen, heard and felt. They are no `HotState` and in no checkpoint, on purpose. But `sausage dev` kept nothing except the state between two ticks, so a game that reloads had no place for them. Their text files were not assets, no call stopped all sound, and rumble never reached a gamepad in `sausage dev`.

## Decision: `[targets] show`
```toml
[targets]
game = "game"
state = "sim.GameState"
show = "game.Show"      # optional; may be in a package of its own
```
```blood
pub struct Show { pub player: fx.Player = fx.Player.new(), pub stage: fx.Stage = fx.Stage.new(1u64) }

pub fn on_reload(mut s: sim.GameState, mut show: Show) needs { platform.Render, platform.Assets, platform.Audio }
pub fn tick(mut s: sim.GameState, mut show: Show, input: platform.InputFrame) needs { platform.Audio, platform.Haptics }
pub fn draw(s: sim.GameState, mut show: Show, view: core.Rect) needs { platform.Render }
/// The state is at another moment now. Needs at most these two.
pub fn on_rewind(s: sim.GameState, mut show: Show) needs { platform.Audio, platform.Haptics } { show.player.clear(mut show.stage) }
```
Every field of the show needs a default, as `Show {}` makes it. Without the key, the generated library is the same as before, to the byte.

1. **A show lives as long as its library is open.** New code gets a new show, as old memory may not have the new form. New assets keep it: `on_reload` runs again with the show as it is.
2. **`on_rewind` runs once for each saved state that is loaded into a game that has started:** going back or on in the timeline, each start of a loop, and a checkpoint after a trap. It runs before the next tick or draw. The load before the first `on_reload` of a new instance is none: that show is empty.
3. **After a trap the show is gone with the state.** The next instance of the same build has an empty show, so `load` answers `HOT_NOT_STARTED`. The host then runs `on_reload`, puts the outside back, and loads again. So the state is exactly that of the checkpoint, and `on_rewind` runs on a show that is filled.
4. **The show has a `std.hot` box of its own,** which knows the box of the state. It is taken first and put back last. So a trap loses both boxes or that of the state alone, and closing drops whatever is left.
5. **New assets are no rewind.** The runner took a checkpoint and loaded it again to run `on_reload`. `Session.start_again` runs it where the game is.

`HOT_ABI` is 3.

## Decision: the asset kind `Data`
`*.vfx.toml`, `*.fx.toml`, `*.sfx.toml`, `*.synth.toml`, `*.mix.toml` and `*.cam.toml` are one kind. The cooked file is the file itself: `platform.Assets.read("fx/hit.fx.toml")` gives its bytes. `packages/cook` reads it first with the package it belongs to, at 60 ticks a second, so a mistake is told when the file is saved, and the version before it stays. For an `.fx.toml` every problem counts, also one that `Player.add_file` would leave out. Whether the files it names exist is not checked. A name that is not there gives no bytes.

A saved one runs `on_reload` again, as a rig does: the runner cannot know what the bytes became.

## Decision: sound and rumble
- **`platform.Audio.stop_all(fade)`** stops every voice, loops and music too. A stopped loop is not in what `audio.save_mixer` saves, so going back to a later checkpoint does not bring it back; going back to an earlier one does.
- **Rumble in `sausage dev` goes to the gamepads,** except from ticks that run again for the timeline. SDL's motors stop 150 ms after the last call, so a game that halts or pauses needs nothing more.
- The table between `packages/guest` and `packages/runner` has version 4.

## Proof
- `examples/dev_proof -- --show` (also part of `--code`): a game with an `fx.Player` in its show. An edit of an effect keeps the show, new code makes it anew, and `on_rewind` runs for the timeline, for each pass of a loop, and after a trap.
- `examples/hot_reload/proof`: its game has a show of half a megabyte. 200 swaps leave less than 2 MB.

## Limits
- **Copy nothing from the show into the state.** The show goes on where the state goes back, so passes of a loop would differ.
- **New code in a repeating loop runs `on_reload` twice:** once for the code, and once as the loop starts from what older code saved. `on_reload` has to be safe to repeat, as before.
- **`draw` may run any number of times for a tick,** also while the game stands still. Move effects on in `tick`.
- **A shipped game has no glue.** Its `app/` holds the show beside the state and passes it on.
- `Player.view` and `Bank.view` are still not in `.sausage/dev/state.json`.
