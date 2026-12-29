# Fireflies

Up to four players gather fireflies in a meadow until the night is over. It is a small whole game, made to show how the parts of the engine go together: `sausage guide spine` explains it, and `sausage new` makes a smaller one of the same build.

```sh
blood build packages/cli -o build/sausage       # in the engine's folder
cd examples/fireflies
../../build/sausage run                         # or: dev, to edit it while it plays; test; build
```

Move with the stick or WASD, and whistle with A or Space: fireflies near you come. Each pad that is plugged in is a player. Escape or Start is the pause.

| Here | What it has |
| --- | --- |
| `sim/src/round.blood` | the rules: walkers, fireflies, the night, and the facts that they tell |
| `game/src/show.blood` | what the facts look and sound like, the scene and the counter |
| `game/src/state.blood`, `spine.blood`, `menu.blood` | the spine: the state, the order of a tick, and the pages around a round |
| `app/src/main.blood`, `keep.blood` | the program that ships, and the files that it keeps |
| `assets/` | the camera, and effects with their sounds and particles, all as text |

The files of the last two code rows are those of the template of `sausage new`, letter for letter. A test in `packages/cli` compares them, so change both: `bun tools/spine_files.ts` copies them from the template.
