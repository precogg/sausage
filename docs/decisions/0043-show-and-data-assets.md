# ADR 0043: The Show, and the Text Files of Effects

- **Date:** 2026-12-23
- **Status:** Accepted; choices 1, 2, 3 and 5 amended by [ADR 0071](0071-each-load-its-own-across-reloads.md)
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

1. **A show lives as long as its instance.** New code gets a new show, as old memory may not have the new form. Since ADR 0071, so does every other `on_reload`: new assets that only the game can take, and a loop or the timeline that starts from what another build saved, put the state into a new instance of the same build. A memory under a living show cannot tell whether the show still holds what it loaded.
2. **`on_rewind` runs once for each saved state that is loaded into a game that has started, in the instance it has:** going back or on in the timeline, and each start of a loop that is not after an edit. It runs before the next tick or draw. The load before the first `on_reload` of a new instance is none: that show is empty.
3. **After a trap the show is gone with the state, and the game goes back as for new code** ([ADR 0071](0071-each-load-its-own-across-reloads.md), section 3). The next instance of the same build gets the last good state, and `on_reload` runs on it with an empty show; what it does, also to the state, stays, and `on_rewind` does not run. A request, a step or a request done again that traps is such a trap too: the host halts, and the runner goes back to the checkpoint before it this way. Until 2026-12-24 the host loaded the checkpoint a second time over what `on_reload` did, so that going back after a trap was exact; but that state named what `on_reload` had just let go of, and the memory needed a second kind of takeover for it. What a game loses: a trap resets the show, and what `on_reload` changes in the state stays changed after a trap. Its one duty: `on_reload` loads again every asset id that the state keeps.
4. **The show has a `std.hot` box of its own,** which knows the box of the state. It is taken first and put back last. So a trap loses both boxes or that of the state alone, and closing drops whatever is left.
5. **New assets are no rewind.** `Session.start_again` takes a checkpoint and loads it into a new instance, whose `on_reload` runs where the game is. What it does to the outside stays.

`HOT_ABI` is 3.

## Decision: the asset kind `Data`
`*.vfx.toml`, `*.fx.toml`, `*.sfx.toml`, `*.synth.toml`, `*.mix.toml`, `*.cam.toml`, `*.theme.toml` ([ADR 0036](0036-ui-stage-transforms-canvas-and-fx.md)) and `*.face.json` are one kind. The cooked file is the file itself: `platform.Assets.read("fx/hit.fx.toml")` gives its bytes. `packages/cook` reads it first with the package it belongs to, at 60 ticks a second, so a mistake is told when the file is saved, and the version before it stays. For an `.fx.toml` every problem counts, also one that `Player.add_file` would leave out. Whether the files it names exist is not checked. A name that is not there gives no bytes.

Files in a format of the game's own are of this kind too, as `NAME.data.EXT`: [ADR 0055](0055-named-meshes-vertex-colors-and-own-files.md).

A saved one runs `on_reload` again, as a rig does: the runner cannot know what the bytes became.

## Decision: sound and rumble
- **`platform.Audio.stop_all(fade)`** stops every voice, loops and music too. A stopped loop is not in what `audio.save_mixer` saves, so going back to a later checkpoint does not bring it back; going back to an earlier one does.
- **Rumble in `sausage dev` goes to the gamepads** once the tick that asked for it has run and its seats count (`runner.feel`), and only from ticks played now: not from ticks that run again for the timeline, not from a loop, which tells of the past, and not from a build that takes over until it did. SDL's motors stop 150 ms after the last call, so a game that halts or pauses needs nothing more.
- The table between `packages/guest` and `packages/runner` has version 4 with it.

## Decision: fonts from the terminal
`sausage font FONT.ttf NAME` writes `assets/NAME.png` and `assets/NAME.face.json`: an MSDF atlas of `cook.Font` and its `text.Face`. The game loads the picture as any other, reads the JSON, and gives both to `text.FontMetrics.new`. Both files are kept with the game, so nobody needs the `.ttf` to build it. A font's license goes with it.

## Decision: the light of a frame
`platform.Render.set_frame_light(platform.SceneLight)` sets the sky, the ambient light and the sun for the next `render_frame` or `render_to`, and only for that. It is not a setting that stays: a game draws its state, and going back to a moment in another place must show the light of that place. A frame without it has the `render.Look` that the renderer was opened with. A light that is out of range is refused as `render.bad_look`, and the frame has that look. The runner keeps it with the frame, for pictures and for frames that are shown again. The table between guest and runner has version 5.

## Proof
- `examples/dev_proof -- --show`: a game with an `fx.Player` in its show. An edit of an effect and new code each make it anew, and `on_rewind` runs for the timeline and for each pass of a loop; after a trap, `on_reload` fills a new show and no rewind is heard.
- `examples/hot_reload/proof`: its game has a show of half a megabyte. 200 swaps leave less than 2 MB.

- `games/ragball` has its effects, sounds and words in a show, and a light for each arena.

## Limits
- **A show cannot hold a `text.Kit`,** as its letter effects are functions, and those do not go into a box. Keep the `FontMetrics` and the laid out text, and make a kit where text is laid out.
- **Copy nothing from the show into the state.** The show goes on where the state goes back, so passes of a loop would differ.
- **New code in a repeating loop runs `on_reload` twice:** once for the code, and once as the loop starts from what older code saved. `on_reload` has to be safe to repeat, as before.
- **`draw` may run any number of times for a tick,** also while the game stands still. Move effects on in `tick`.
- **A shipped game has no glue.** Its `app/` holds the show beside the state and passes it on.
- `Player.view` and `Bank.view` are still not in `.sausage/dev/state.json`.
