# Working on this game

- `sausage check` and `sausage test` after every change. `sausage guide` lists the topics; read `project` and `hotreload` first.
- `sim/` has the state and the rules, `game/` the input, camera and HUD. Never edit `.sausage/`.
- What changes the match goes into `sim.GameState`. What only looks, sounds or shakes goes into `game.Show`, which starts afresh after a rewind; `sim/` must never read it, or loops stop repeating exactly.
- `shell/` is for the shipped program alone; `sausage dev` does not run it. Its menus are tested in `tests/src/shell_tests.blood`, with every device faked.
- Two seats must have the same chances. `sausage x --release balance --matches 20` plays bot matches and fails when one side has better chances: run it after a change to `sim/`.
- Sounds: `sausage guide audio`. `.sausage/dev/state.json` and a loop's `trace.jsonl` say what was heard.
- `assets/` has the pictures, meshes, shaders, sounds and figures, by the names `on_reload` reads. Saving one shows it at once, without a build. `sausage guide assets`.
- While `sausage dev` runs, a saved edit is in the running game within a second. `.sausage/dev/state.json` has the live state.

## To see something in the game, ask the player

Do not write a script that steers the game into a situation. Ask, and the user plays it in seconds:

```sh
sausage ask "Run at the edge and jump at the last moment"   # waits; you get a filmstrip, the input, the states and a loop
# edit the code; it reloads by itself, and the same moment plays again
sausage loop wait                                           # how it ends under your edit, with before and after pictures
sausage look                                                # a picture of the game as it is now, and a warning of surfaces that flicker (--fights marks them)
```

Look at the pictures these name; they show what numbers do not. `ask` needs a `sausage dev` with a window; if none runs, ask the user to start it. More: `sausage guide ask`.

To tell the player something, or to point at a place in the picture, use `sausage say "It clips the wall here" --at TICK --arrow 0.6,0.4,0.5,0.5`. With `--wait` you get their reply. More: `sausage guide say`.
A rule that must stay true belongs in a test in `sim/` or `tests/`.
