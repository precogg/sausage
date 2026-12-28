# sandbox_scene

Three rooms out of blueprints, in which somebody walks around with a lantern. It shows how a game uses `packages/scene`
([ADR 0081](../../docs/decisions/0081-blueprints-and-scenes.md)), and it is meant to be copied.

```sh
blood build packages/cli -o build/sausage     # in the repository's root, once
cd examples/sandbox_scene
../../build/sausage dev                       # play, and edit assets/ meanwhile
../../build/sausage test --max-allocs 0
../../build/sausage cook --show levels/house
../../build/sausage edit look --frame strongbox --overlays all     # while `sausage dev` plays: a picture in .sausage/dev/edit.png
bun tools/proof.ts                            # edits a copy while it plays; JSON, and pictures in build/sandbox_scene
bun tools/look_proof.ts                       # looks at a copy while it plays; the same in build/sandbox_scene_look
bun tools/edit_proof.ts                       # changes a copy with `sausage edit`, several programs at once, some of them killed; JSON
bun tools/receipt_proof.ts                    # changes a copy while it plays, and sees each change in the game; the same in build/sandbox_scene_receipt
bun tools/yard_proof.ts                       # plays the yard in a copy, in loops, on the timeline and as a take; the same in build/sandbox_scene_yard
bun tools/yard_times.ts                       # what the yard costs on this machine, by hand, about two minutes; JSON
```

Left stick or WASD walks. South hits a crate or the figure, west switches the nearest lamp, north shows what is where, and east opens the yard
behind the house. There everything that takes long comes in steps while you play ([ADR 0100](../../docs/decisions/0100-jobs-and-effort-budgeting.md)).
`sausage request yard 40` opens it too, with a new lot every 40 ticks, `sausage request yard` tells about it, and `yard off` shuts it.

Try this while it plays: push a crate away, then change `at` of `crate_1` in `assets/rooms/store.scene.toml` and add
`data = { hp = 50 }` to it. The room is there twice: the crate you pushed stays, and the other one goes where
the file says.

## Where to look

| File | What it shows |
| --- | --- |
| `assets/levels/house.scene.toml` | Scenes in a scene, one of them twice, and changes to what is in them |
| `assets/kit/`, `assets/props/`, `assets/traits/` | `extends`, traits, parameters, variants, parts and sockets |
| `assets/people/watcher.bp.toml` | Things on the joints of an animated model |
| `sim/src/data.blood` | The schema of `[data]`, and the structs it becomes |
| `game/src/level.blood` | From a cooked level to things, bodies and areas, and from an edited level to the same ones: `GameState.take`, with `packages/scene_physics` ([ADR 0088](../../docs/decisions/0088-scene-physics.md)) |
| `game/src/spine.blood` | The order of a tick: physics, joints, graph, areas |
| `game/src/show.blood` | Meshes, static batches, lamps and sounds |
| `game/src/yard.blood` | A scene that comes in steps, 24 bodies a tick, and takes the place of the one before: `scene_physics.SceneSpawnStepper` |
| `sim/src/folk.blood`, `sim/src/land.blood` | 200 that think in turns and share a budget for their ways, and ground out of a `jobs.JobQueue` |
| `game/src/yard_show.blood` | `frame` in `sausage.toml`: files that load and pictures that are painted with what a frame has left, and what the show does after a reload or a jump |
| `editor/src/main.blood` | What `sausage edit look` needs of a game: what it shows, and `draw_scene` through another camera ([ADR 0093](../../docs/decisions/0093-visual-editor.md)). It never ships |
| `tests/src/play_tests.blood` | The merge, and a blueprint in code |
| `tests/src/ground_tests.blood` | The ground that `[nav]` makes out of the house, held against physics: a ray at each of 1,000 places ([ADR 0096](../../docs/decisions/0096-navmesh-from-3d-scenes.md)) |
| `tests/src/yard_tests.blood` | The same state after each tick with six made-up clocks, over a reload in the middle and after going back |
| `tests/src/collider_tests.blood` | What `mass`, `friction`, `restitution`, `swept` and `motion = "upright"` do |

`tools/make_models.ts` makes `kit.glb`, `watcher.glb`, `pics/boards.png` and what is in `yard/`. A game would have them from Blender.
