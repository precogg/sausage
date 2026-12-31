# ADR 0046: Opaque Meshes Share Draw Calls in Any Order

- **Date:** 2026-12-23
- **Status:** Accepted
- **Refines:** [ADR 0007](0007-gpu-and-render-as-built.md), [ADR 0030](0030-dev-perf-hud-and-flight-recorder.md), [ADR 0045](0045-render-look-post-processing-and-quality.md)

## Context

The renderer has always drawn meshes with instancing, but only neighbours in the game's list with the same mesh and material shared a draw call. A game that lists its figures one after the other, each with a body, a head and a hat, got no sharing at all. ADR 0007 told games to sort. That is work for every game, and nothing showed when one got it wrong.

## Decision

1. **The renderer groups solid meshes by mesh and material.** The game's list may have any order. `platform.Render`, the shaders and the C side stay as they are.
2. **The order is fixed, and part of the contract.** Batches are drawn in the order of their first members, and members in the order given. The same list always gives the same draw calls. A list that is already grouped is drawn exactly as before.
3. **What shows can change in one case:** two solid surfaces that lie exactly on each other, of different batches. The first one drawn shows, and that is now decided by whose *batch* starts first. Within a batch it is still the first in the list. Move one of the two, or use a decal.
4. **One stream for the whole frame.** Instances go up once, in the order of the batches, and every pane, cascade and pass draws ranges of it. The balls that shadows are culled by have the same order.
5. **See-through meshes are not grouped.** Their order is their distance, as in ADR 0041, and only neighbours in that order share a draw call.

The renderer notes spans of alike neighbours, not single draws, and chains the spans of a batch. A map finds the batch, and is asked only when a span begins. Instances are written as the list is read; only when a batch is gone back to are they written anew, span by span. So a long list that is grouped costs little more than its copy. All room is kept from frame to frame.

## Seeing what it does

| Where | What |
|---|---|
| `render.Stats` | `mesh_runs` (batches), `mesh_neighbours` (what they would be if only neighbours shared), `mesh_run_max`, `mesh_bytes` (instances sent to the GPU), `draws` (the whole frame) |
| `Session.batches()` | mesh, material, first instance and count of every batch |
| `Session.describe()` | `instances` next to `draws` for each pass, which also shows what the shadow cascades leave out |
| Perf channel `render` | `mesh_batches` and `mesh_neighbours` for each tick |
| `PostProcess.view = .Batches`, or `view = "batches"` in a `.look.toml` | each batch in its own color, without fog and without the rest of the camera's look |

Many batches with a small `mesh_run_max` mean many materials or meshes that could be one: give what differs in `inst_0..3` and `param_0..3` and not in a material of its own.

`DebugView` has a new value, so `SAUSAGE_API_VERSION` is 12.

## Evidence

`render_proof --batch-bench`: small meshes of 32 kinds (8 meshes, 4 materials) at 1280x720 on an RTX 3070, one pane. The median, in milliseconds. "Mixed" has no two alike next to each other. "CPU" is from the call of `render_frame` to its return, "whole" until the GPU is done.

| Meshes | List | Draw calls, before → now | CPU, before → now | Whole, before → now |
|---|---|---|---|---|
| 1,000 | mixed | 3,004 → 100 | 0.87 → 0.08 | 1.55 → 0.79 |
| 1,000 | grouped | 100 → 100 | 0.07 → 0.07 | 0.74 → 0.79 |
| 10,000 | mixed | 30,004 → 100 | 14.0 → 0.27 | 15.1 → 1.09 |
| 10,000 | grouped | 100 → 100 | 0.17 → 0.17 | 0.96 → 1.00 |
| 100,000 | mixed | 300,004 → 100 | 185 → 2.7 | 227 → 8.0 |
| 100,000 | grouped | 100 → 100 | 1.48 → 1.61 | 7.2 → 6.9 |

- **The stadiums of the first large game** gain nothing: 17,600 to 84,300 meshes a frame that it already hands over in 190 to 510 groups. The largest takes 1.6 ms of CPU time in `render_frame` before and 1.7 ms after, one of 40,000 meshes 1.16 and 1.15. A first version that noted every draw took 0.24 ms longer there, which the small meshes above did not show.
- **`render_proof --load`**, the full frame of ADR 0041 with four panes, goes from 1,526 draw calls to 1,206. Its time stays as it was within 2 % (1.12 and 1.14 ms): what costs there is not the draw calls.
- **The pictures of `render_proof`**, with and without `--glass`, are the same to the last byte as before.

- **Tests** hold the order, the stats, the culling balls against the instances, and no heap allocation in a steady frame of 3,000 mixed meshes. On a GPU, the picture of a mixed list is the same to the last byte as that of the grouped one, with two poses, instance colors, outlines, two panes, and both kinds of shadow maps.

## Alternatives

- **Leaving it to games.** Each would write the same sort, and find out late that it has to.
- **Sorting by material and then mesh.** It could save changes of pipeline, but it changes the order even of lists that are grouped, and which of two surfaces on each other shows would depend on ids, that is on the order of loading.
- **An opt-out for lists that must keep their order.** Nothing needs it so far.

## Limits

- **Every instance is packed and sent again in every frame**, 76 bytes each (88 since [ADR 0060](0060-kept-meshes-values-of-a-frame-and-stretch.md) gave each a stretch), also of things that never move. In a stadium of 84,300 meshes that is 6.4 MB and most of the frame's CPU time. What does not move can stay on the GPU instead: see [ADR 0047](0047-kept-meshes-and-poses-on-the-gpu.md).
- **Solid meshes are not culled by the camera**, only by the shadow cascades. All of them reach the GPU, for each pane.
- **`DebugView.Batches` shows solid meshes only.** Boxes, which are always one draw call, and see-through things look as usual.
