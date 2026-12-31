# sandbox_nav

A house on two floors with a yard, and bodies that find their way through it. It shows how a game uses `packages/nav`
([ADR 0082](../../docs/decisions/0082-navigation-and-pathfinding.md)), and it is meant to be copied.

```sh
blood build packages/cli -o build/sausage     # in the repository's root, once
cd examples/sandbox_nav
../../build/sausage cook                      # once: there are no assets, but `dev` asks for the file
../../build/sausage dev                       # play
../../build/sausage test --max-allocs 0
../../build/sausage x lab sweep jam 12 lag=0.15   # one scene from twelve seeds, in numbers
bun tools/proof.ts                            # all of it without a screen; JSON, and pictures in build/sandbox_nav
```

| Button | What it does |
| --- | --- |
| Left stick | Walks the yellow one, whom all others avoid |
| R1, L1 | The next scene, the one before |
| Start | The same scene from another seed |
| South, east | Opens and shuts the wide door, the narrow door |
| West, north | Picks the next body; the camera follows it |
| D-pad up, left, right, down | Flower, corridor, arrows of the flow field, links |
| Select | The overlays for all bodies, not only for the picked one |

Blue is on its way and green has arrived. Orange waits, amber is on a ladder or a wall, red is stuck, magenta steps back for
somebody, and black is off the map. The picked one has a white hat.

Try this: play `stander`, where somebody stands in the narrow door, and shut the wide door. All wait. Walk away, and they go through.

`sausage request` can do all that the pad does and more: `"scene door 3"`, `"door wide 60"` (switches it every 60 ticks), `"body 4"`,
`"overlay all on"`. `"view"` gives the whole lab in numbers. A wrong word is answered with those that there are.

## Scenes

| Name | What happens |
| --- | --- |
| `free` | 16 on all floors walk anywhere: ramp, bridge, ladder and wall |
| `door` | The wide door opens and shuts while they are on their way |
| `ladder`, `vault` | A link for one at a time, and one for three |
| `swarm` | 100 on one `FlowField` in the yard |
| `jam` | Ten from each side at a door for one |
| `crossing`, `circle` | Two streams that cross, and 24 who change places |
| `stander`, `shut` | Somebody stands in the narrow door for ever, with another door and without one |

## Where to look

| File | What it shows |
| --- | --- |
| `sim/src/level.blood` | One house as boxes to look at, out of which `nav_bake` makes a `NavMesh` with its doors as zones, and as cells for a `NavGrid` |
| `sim/src/lab.blood` | The order of a tick; doors; how a game moves a body over a link; a door that becomes dear when somebody stands in it |
| `sim/src/scenes.blood` | Who is where, and where they want to go |
| `sim/src/view.blood` | The lab in numbers, with the count of turns and shakes |
| `game/src/state.blood` | What is saved, and the memory that is only shared |
| `game/src/show.blood` | The overlays |
| `tests/src/play_tests.blood` | Scenes to their end without a screen, and a saved state that goes on |
| `tools/proof.ts` | All scenes with a screen, with filmstrips and a take that plays again |
