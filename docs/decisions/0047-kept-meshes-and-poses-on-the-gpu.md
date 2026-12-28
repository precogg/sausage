# ADR 0047: Meshes and Poses That Stay on the GPU

- **Date:** 2026-12-23
- **Status:** Accepted
- **Refines:** [ADR 0007](0007-gpu-and-render-as-built.md), [ADR 0027](0027-scoped-assets-and-transitions.md), [ADR 0046](0046-opaque-mesh-batching.md)

## Context

A frame's meshes are a list that the game hands over anew each time. ADR 0046 made the draw calls few, whatever the order. What is left is the list itself: in the largest stadium of the first large game 84,300 meshes a frame, 6.4 MB, and about 2.2 ms of CPU time to choose, copy, pack and send them. None of them moves.

- About half are seats. They are the same in every frame.
- The other half are figures that stand still but play a loop, each at its own moment. The game picks a pose for each, so `first_joint` changes in every frame, and nothing could stay.

So the two belong together. Keeping meshes is worth only half without choosing poses on the GPU, and the poses decide what a kept mesh has to know.

The game also has its own code that leaves out groups by distance and by view. Every game with a large place needs the same.

## Decision

### 1. A kept set: meshes that go up once

```blood
let poses = platform.Render.keep_poses(joints, 36u32)              // rows of 36 joints
let stand = platform.Render.keep_meshes(meshes, parts, poses)      // [KeptMesh], [KeptPart]
// in each frame, before render_frame:
platform.Render.set_frame_kept([platform.DrawKept { kept: stand.raw, clip: platform.PoseClip { first_row: 0u32, rows: 48u32, seconds: s.time } }])
```

- **`KeptMesh`** is a place, a turn, a scale, `first_joint`, `inst_0..3` and `param_0..3`, as in `DrawMesh`. Where that has its mesh and material, this has `phase` and `delay`. Both are 19 words, so one set of pipelines and shaders draws both.
- **`KeptPart`** is a run of them with one mesh, one material, and the distances `near` and `far` between which it shows. It is what is drawn or left out as a whole. Two parts over the same place with other meshes and distances are two levels of detail.
- **`DrawKept`** draws a set, or some of its parts, in one frame. It can take another material, throw no shadow, and add to `inst_0..3` of every mesh, for what changes with the frame, such as a mood. It says which poses play.

A set is not the frame's state. What is drawn is still said anew in each frame, like lamps and the look, so rewinding and reloading cannot leave the wrong things on screen. Only the data stays.

### 2. The renderer finds the bounds and leaves out what does not show

It works out a ball around each part from the meshes and places it is given. For figures the ball holds every pose of the table. The game cannot give a wrong one, and a mesh that is swapped while the game runs widens it.

- For each pane, a part is left out when its middle is nearer than `near`, or as far as `far` or farther, or when its ball is outside the view.
- For the shadows, a part counts also when it is out of the view, as long as it can throw a shadow into the map or the cascade. Distances are from the pane's camera, so that a thing and its shadow have the same level of detail.

### 3. Poses are rows of joints, and the vertex shader picks the row

`keep_poses` keeps a table: rows of so many joints each, and `first_joint` of a kept mesh counts from the start of a row. So figures of several bodies can share a row. A clip is a run of rows.

- A clip loops, or with `once` stays on its last row. `rate` is in rows a second.
- `KeptMesh.phase` is how many rows a mesh is ahead in a loop. With a number of its own nobody moves in step with their neighbour.
- `KeptMesh.delay` is how many seconds later than the others a mesh changes from `DrawKept.before` to `DrawKept.clip`, times `delay_scale`. With the distance along a stand it is a wave; with a random number, people who get up one after the other. `clip.seconds` counts from the moment of the change, and before it is below 0.

- `DrawKept.fade` is how many seconds each figure takes to go over, from its own moment on. Meanwhile both clips play, and the shader mixes the two matrices of each vertex. Only a figure that is going over costs two poses. The ball of its part holds that too: a mix never reaches farther than the poses it is made of.

The time is the game's own. The same numbers give the same picture, so replays hold.

### 4. Only solid meshes

See-through ones have to be sorted by distance in every frame (ADR 0041), so `keep_meshes` refuses a part with such a material. They stay in the list of `render_frame`. Kept meshes are drawn after the solid ones of that list, in the order of `DrawKept` and then of the parts.

### 5. Wrong data is refused where it is made

`keep_meshes` and `keep_poses` look at everything once and name the first thing that is wrong: a run past the end, an unknown mesh or material, joints that do not fit in a row, a number that is none. In a frame, a `DrawKept` that cannot be drawn is left out, told and counted. A part whose mesh, material or texture has been released is left out and counted, as in ADR 0027.

`release_kept` and `release_poses` free them. While `sausage dev` runs, the same data gives the same id after a reload, as with every other asset.

## Seeing what it does

| Where | What |
|---|---|
| `render.Stats` | `kept_meshes` (drawn, all panes together), `kept_parts`, `kept_culled` (parts left out by distance or view), `skipped_kept`, `loaded_kept`, `loaded_poses`, `kept_bytes` (held on the GPU) |
| `Session.kept()` | every set with its parts and their balls |
| Perf channel `render` | `kept_meshes` for each tick |
| `DebugView.Batches` | each part in its own color |

The table of functions for game libraries has three more, so a game library has to be built anew.

## Evidence

**The stadiums of the first large game**, in a copy of it that keeps its sets where it made a list before. From above at 1280x720, RTX 3070. The CPU time to describe and submit a frame, with the GPU idle at its start so that no waiting is in it, and the whole frame when they follow each other. Medians of three runs, in milliseconds.

| Stadium | Meshes a frame | CPU, list → kept | Whole frame, list → kept |
|---|---|---|---|
| Stockyard | 84,200 | 2.26 → 0.45 | 2.46 → 1.55 |
| Jackpot | 63,400 | 1.53 → 0.28 | 1.69 → 1.53 |
| Icebox | 17,600 | 0.97 → 0.56 | 0.99 → 0.93 |

The whole frame is now the GPU's time. The sets take 6 to 21 MB there, and 9 to 38 ms to make when a stadium is loaded.

**`render_proof --batch-bench`**, small meshes of 32 kinds, CPU time in milliseconds:

| Meshes | In the list, grouped | Kept |
|---|---|---|
| 1,000 | 0.07 | 0.06 |
| 10,000 | 0.16 | 0.06 |
| 100,000 | 1.5 | 0.11 |

Lists cost what they did before.

**A fade** of all figures at once, 39,700 of them in the Stockyard, makes its whole frame 1.544 ms instead of 1.536. Without one the shader takes as long as before there was any.

**Pictures.** A test on the GPU draws figures and balls once from the list, with the pose of each worked out on the CPU, and once kept: with phases, delays, clips that loop and that do not, outlines, occlusion, both kinds of shadow maps and two panes, the two are the same to the last byte. The stadiums were compared in the same way, eight of them from two places, with every part in the list that is at the right distance, in view or not: fifteen of the sixteen pictures are the same to the last byte, and one has 3 pixels that differ by 1 of 255. Three of the fifteen are so only when their stadium is loaded alone: after others, two runs of one and the same program differ there too.

A fade was compared in the same way, with each figure's matrices mixed on the CPU: also the same to the last byte.

**Tests** also hold what each pane and shadow map leaves out, the diagnostics, that releasing leaves nothing on the GPU, that ids last over a reload, and no heap allocation in a steady frame of 2,000 parts.

## Alternatives

- **A handle for each part.** The largest stadium has 4,700, each with a buffer and an upload of its own, and a frame would hand over as many draws. Parts of one set need one buffer and one `DrawKept`.
- **Bounds from the game.** Cheaper to write, but a ball that is too small makes things vanish at the edge of the picture, and only from some places.
- **Culling in a compute shader**, for single meshes. It needs compute pipelines and indirect draws, which `platform.Gpu` does not have. Culling some thousand balls takes little on the CPU.
- **Finding out by itself which meshes of the list never change.** To compare them costs as much as to send them.
- **Clips in textures** (vertex animation). It is faster for figures of few vertices, but it needs textures in vertex shaders and another way to cook. The table of joints takes the meshes and clips there are.

## Limits

- **A set cannot be changed in part.** Release it and keep another. Things that move belong into the list of `render_frame`. What changes in every frame for each of many meshes, such as a lift and a light, can be given on top of the set instead: see [ADR 0060](0060-kept-meshes-values-of-a-frame-and-stretch.md).
- **A pose is one row.** There is no mixing between two rows of a clip. At 24 rows a second it does not show at the size of a figure in a stand.
- **A fade mixes matrices**, not turns. Between two poses in which a limb points opposite ways it gets thinner half way. Over a quarter of a second, and at that size, it is not seen.
- **One change at a time.** A draw knows two clips. A figure that is still going over when the next change begins jumps to where that one starts.
- **A mesh with a `delay` plays `before` until it is over**, also when a draw means only one clip. Set `delay_scale` to 0 then.
- **Balls of figures are generous**, as they hold every pose of the table around every joint.
