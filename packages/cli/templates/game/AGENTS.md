# Working on this game

- `sausage check` and `sausage test` after every change. `sausage guide` lists the topics; read `spine`, `project` and `hotreload` first.
- What a function of the engine takes and what a type has: `blood show --sig --docs geo.MeshBuilder.add_box`, `blood show scene.ResolvedEntry`. More: `sausage guide api`.
- `sim/` has the rules and the facts that they tell. `game/src/show.blood` has what those look and sound like. `game/src/state.blood`, `spine.blood` and `menu.blood` are the same in every game that begins this way: who owns what, the order of a tick, and the pages around a round. `app/` has the window and the player's files. Never edit `.sausage/`.
- What a tick decides by goes in `GameState`, what is only seen, heard or felt in `GameShow`. Something that happened is a `sim.Fact`: emit it in the rules, and give it an effect in `hear`.
- Sounds: `sausage guide audio`. `.sausage/dev/state.json` and a loop's `trace.jsonl` say what was heard.
- `assets/` has the pictures, meshes, shaders, sounds and figures, by the names `load_set` reads. Saving one shows it at once, without a build. `sausage guide assets`.
- `sausage x` lists the tools of this game, and `sausage x jump` runs one. Put your own, such as a sweep of the rules or a view of the models, into `dev/`: `sausage guide commands`.
- While `sausage dev` runs, a saved edit of the code is in the running game after 1 to 5 seconds, and later on a very busy machine; a small file in assets/ is there at once. Until then the old code plays: `sausage dev` says when it has reloaded, and `sausage loop wait` waits for it. `.sausage/dev/state.json` has the live state.

## To see something in the game, ask the player

Do not write a script that steers the game into a situation. Ask, and the user plays it in seconds:

```sh
sausage ask "Run at the edge and jump at the last moment"   # waits; you get a filmstrip, the input, the states and a loop
# edit the code; it reloads by itself, and the same moment plays again
sausage loop wait                                           # how it ends under your edit, with before and after pictures
sausage look                                                # a picture of the game as it is now, and a warning of surfaces that flicker (--fights marks them)
```

With nobody at the screen, play it yourself without a window, with a pad that is not there, and get the same pictures: `sausage guide play`. End the `sausage dev` you started with `sausage dev --stop`, never with `pkill`: others may run.

To put the game somewhere yourself, give it an `on_request` and use `sausage request --hold {...}`: `sausage guide request`.

Look at the pictures these name; they show what numbers do not. `ask` needs a `sausage dev` with a window; if none runs, ask the user to start it. More: `sausage guide ask`.

To tell the player something, or to point at a place in the picture, use `sausage say "It clips the wall here" --at TICK --arrow 0.6,0.4,0.5,0.5`. With `--wait` you get their reply. More: `sausage guide say`.
A rule that must stay true belongs in a test in `sim/` or `tests/`.
