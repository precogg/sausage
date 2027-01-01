# ADR 0060: Values of Their Own for Kept Meshes in Each Frame, and a Stretch Along Each Axis

- **Date:** 2026-12-24
- **Status:** Accepted
- **Refines:** [ADR 0046](0046-opaque-mesh-batching.md), [ADR 0047](0047-kept-meshes-and-poses-on-the-gpu.md), [ADR 0049](0049-custom-vertex-shaders.md)

## Context

A set of kept meshes (ADR 0047) is the same in every frame but for its clip. In the shows of the first large game a wave of light runs through the stands: each of some 40,000 figures is lifted and lit by an amount of its own, worked out anew in every frame from where it sits and from the show. A kept set could not do that, so in a show the game put every figure back into the list of `render_frame`. ADR 0049 gave meshes vertex shaders, but the show is the game's own code, not a formula that fits in `frame.game`.

Its frame went from 3 to 9 ms to about 28 ms in a show, and at times 80, and that was first taken for the cost of the list. It was not. Measured in a copy of the game's stadium lab (1280x720, RTX 3070, the show held), in milliseconds of a release build and of `sausage dev`:

| | release | dev |
|---|---|---|
| Today's engine with the shadow bounds of listed meshes worked out joint by joint as in the original renderer | 38.3 | 121 |
| The list today | 5.7 | 13.2 |
| Kept, with values of the frame and levels sharing them (§1) | 5.8 | 12.4 |
| Kept, without the wave | 5.6 | 5.8 |

So the 28 to 80 ms were shadow bounds worked out joint by joint for meshes that cast none, which the earlier optimization fixed. The list now costs about what kept meshes do in a release build. What this ADR adds is a way for crowds far larger than that one, and for a game whose own loop over the figures is slow, as in `sausage dev`: it is not what made the show fast.

Its stands are also built of modules that are stretched to fit, each stretch a mesh of its own: an instance has only one scale.

## Decision

### 1. A draw can give each mesh of a set values of its own

```blood
// in each frame, before render_frame: one value for each mesh of the set, in its order
platform.Render.set_frame_kept_live(values)          // [KeptLive]
platform.Render.set_frame_kept([platform.DrawKept { kept: crowd.raw, clip, live: 1u32 }])
```

- **`KeptLive`** is a move in metres along the axes of the world, `move_x..z`, and what is added to `param_0..3`. 28 bytes.
- **`DrawKept.live`**, when it is not 0, says where in the frame's list the value of the set's first mesh is: mesh `k` has the one at `live - 1 + k`. The list needs one for every mesh of the set. Draws of the same set with the same `live` share them, so a set drawn in several runs of parts sends them once.
- **One call** hands over all values of a frame, however many sets and figures there are. Across `sausage dev` it is one call through the table of the game library, never one per figure, and the runner keeps them with the frame it shows again.
- They are for one frame, like the draws themselves. A frame that is not given them has none, and a draw that names them is left out.
- **Levels of detail share them.** A value belongs to a mesh of the set, and every part whose `first` and `count` cover that mesh reads it. So the levels of a figure, and of what it wears, are parts over the same run of meshes, each with its `near` and `far`, and the figure has one value for all of them:

```blood
// one KeptMesh a figure; every level is a part over the same rows
for level in [body_fine, body_mid, body_rough, hat_fine, hat_rough] {     // KeptParts with mesh, material, near, far
    for row in rows { parts.push(platform.KeptPart { first: row.first, count: row.count, ..level }) }
}
```

  A mesh of a level is made to sit where the figure is kept, so a hat is modelled above the origin of the figure. Kept apart, with a copy of the figures for each level, the same scene needs a value for every copy. In the game's stadium lab sharing them took a frame from 158,916 values to 61,523, and the frame in `sausage dev` from 22.7 to 12.4 ms; in the synthetic crowd of the evidence, from five values a figure to one.

The renderer writes the values of each set and `live` into a buffer of its own, which a third vertex buffer of the mesh pipelines reads once per instance, next to the instances that stay. The buffers stay from frame to frame, and each set takes the smallest free one that holds its values, so that they are as large as the sets, whatever order they are drawn in. A draw call cannot start a vertex buffer at an offset, so one buffer for all values of a frame would need a change of `platform.DrawCall`. Meshes of the list and kept draws without values read a buffer of zeros instead. So the shaders are one for all, and a mesh without values costs nothing that it did not cost before but 28 bytes of zeros read from a buffer that stays.

### 2. Everything that places a mesh sees them

- **Shadows, outlines, depth, the view of batches** all place a vertex with `place(i, p)` in shaders/mesh.part.saus.wgsl, which adds `i.live_move`.
- **Bounds:** the ball of each part grows, in this frame, by the farthest that any of its meshes moves, before the culling of each pane and of each shadow cascade. A figure moved into view from outside it is drawn, and so is its shadow.
- **Distance does not move.** `near` and `far` of a part are held against where its meshes rest, also in shadows. A part is drawn or left out as a whole, so going by where they are moved would need a test of every mesh on the CPU, each frame; and of levels whose ranges border each other, two or none would show while a figure moved across the border. So exactly one level shows, and a figure 25 m away with a `far` of 20, moved 10 m nearer, keeps the level of 25 m. A move is meant for a lift, a sway or a step, not for crossing the range of a level.
- **Vertex shaders of a game** (ADR 0049): `mesh_vertex(v, i)` gives the vertex moved and `param` with the values added. `param_of(i)` is the same sum for a shader that reads the instance itself; `i.param` alone is what was kept, and `i.live_move` and `i.live_param` are the frame's. shaders/surface_vert.part.saus.wgsl says so at its top.

### 3. Wrong values are refused where they are drawn

A `live` whose values end before the last mesh of the set, or a value that is no number or whose move is too large to square, leaves that draw out with a `kept.bad` diagnostic (`draws[i].live` or `live[k]`), and counts it in `skipped_kept`. Other draws are drawn. Each of the seven numbers is tested on its own: large ones whose sum is not a number are fine.

### 4. A stretch along each axis

`DrawMesh` and `KeptMesh` have `stretch_x`, `stretch_y` and `stretch_z` after `scale`, 1 by default. They multiply `scale` along the mesh's own axes, before the turn, for meshes in the list, in batches and kept alike.

- **Normals** are multiplied by the cofactor of the stretch, `(y·z, x·z, x·y)`, and normalized: the inverse transpose without a division. A stretch of 0 flattens a mesh, which stays lit. Without a stretch the normal is exactly what it was.
- **Bounds** of kept parts, of things that throw a shadow and of see-through things that are sorted grow with the largest stretch. `keep_meshes` refuses a stretch that is no number, and so does `render_frame` for a mesh of the list: it is left out, counted in `skipped_meshes`, and a `mesh.bad` diagnostic names it, `meshes[i]`. That is three tests of a number a listed mesh; the list is not otherwise looked at.
- Below 0 a stretch mirrors the mesh, which turns it inside out as a scale below 0 does.

`DrawMesh` and `KeptMesh` are 22 words now instead of 19. In the vertex shader `i.scale` is a `vec4f`: the scale, then the three stretches. No shader of the engine, its examples or its games read it.

## Seeing what it does

| Where | What |
|---|---|
| `render.Stats` | `kept_live` (meshes with values in the frame, once per set and `live`), `kept_live_bytes` (what they took on their way to the GPU), `kept_live_held` (what the buffers for them take) |
| `render.Stats.skipped_kept`, `skipped_meshes` and `Session.last_error()` | draws whose values were missing or no number, listed meshes whose stretch was none |
| `Session.kept()` | the balls of the parts at rest; the growth of a frame is in `kept_culled` and `kept_parts` |

`DrawMesh`, `KeptMesh` and `DrawKept` changed, and the table of the game library has one more function: `SAUSAGE_API_VERSION` went up, and a game library has to be built anew. A test holds every slot of the runner's table against the function that raw.blood names for it, in the order of sausage_api.h. `platform.DrawCall` and `platform.PipelineDesc` take three vertex buffers.

## Evidence

**`render_proof --crowd-bench`**, a synthetic scene: figures with one joint that play a loop, in rows on a slope, 1280x720, shadows of four cascades, RTX 3070. A wave of lift and light runs through them. `list` hands every figure over in the list, with its pose, as the game had to; `live` keeps them and gives only their values; `kept` draws them without a wave. Medians of 200 frames in milliseconds, and the median of six runs. "CPU" includes the game's own loop over the figures. Before is the engine without this change.

| Figures | list, CPU before → after | list, whole before → after | live, CPU | live, whole | kept, whole before → after |
|---|---|---|---|---|---|
| 20,000 | 1.03 → 1.04 | 3.29 → 2.92 | 0.28 | 2.56 | 2.13 → 2.08 |
| 40,000 | 2.39 → 2.13 | 5.72 → 5.08 | 0.61 | 4.40 | 3.92 → 3.56 |
| 80,000 | 4.48 → 4.21 | 11.64 → 9.74 | 1.02 | 8.06 | 11.51 → 6.75 |

The machine was shared: the load average was 18 to 28, one to seven other programs used the GPU in every run, and single frames took up to 125 ms. The runs of the old engine were hit harder, which is why its medians are the higher ones; the run medians of the list lay from 0.88 to 1.75 ms at 20,000 before, and from 0.92 to 1.25 after. The fastest frame of each run is steadier: of those, the list's CPU time went from 0.84 to 0.91, 1.72 to 1.80 and 3.49 to 3.69 ms, 4 to 8 % more, as its instances are 16 % larger.

- With values of their own, figures cost about a quarter of the CPU time of the list, and their whole frame is what the kept figures without a wave take, plus 0.5 to 1.3 ms.
- **The stretch of a listed mesh is tested** (§4) at no cost that six runs could tell: the medians of the list were within 4 % of those of a build without the test and its fastest frames within 3 %, and that build differed by 2 % from the engine before the review. A first version with `std.f32.is_finite`, which is not an intrinsic in Blood 0.0.19, cost 8 % of the fastest frames at 80,000. The test looks at the bits of the exponent now, in locals only, and the diagnostic is made after the loop.
- **A first build** made the list 50 % slower: when the shadow ball of a mesh grew, the compiler stopped inlining `V3.cross` there, and each call waited for the arguments it had just been given. `V3.cross` and `Quat.rotate` are `@inline` now.

**Levels that share values**, in the same bench and runs: each figure has three levels and a hat of two, with ranges that overlap, from 125 to 200 m. `list-levels` picks two meshes a figure in the game's loop; `levels` keeps the five parts over the same run of meshes (§1); `apart` keeps a copy of the figures for each level. All three draw the same meshes.

| Figures | meshes drawn | list-levels, CPU / whole | levels, CPU / whole | apart, CPU / whole | values: levels / apart |
|---|---|---|---|---|---|
| 20,000 | 40,000 | 2.94 / 7.21 | 0.59 / 5.04 | 1.62 / 6.94 | 20,000 / 100,000 |
| 40,000 | 78,500 | 5.13 / 10.24 | 0.96 / 7.76 | 3.00 / 10.15 | 40,000 / 200,000 |
| 80,000 | 118,500 | 8.21 / 15.06 | 2.04 / 10.75 | 6.10 / 15.78 | 80,000 / 400,000 |

Sharing gives a fifth of the values here, and the frame 2 to 5 ms less than with a copy for each level. These are the savings of this synthetic scene; those of the game's lab are in §1.

**Pictures**, on a GPU: kept figures with poses, a move every way and more of each number are the same to the last byte as the same figures moved and numbered in the list, with outlines, occlusion, both kinds of shadow maps and two panes; without the values the picture is another. A game's vertex shader that lifts by `param_of(i).w` draws the same picture kept and listed, in its shadow too. A ball stretched along three axes and turned looks like a mesh made so on the CPU, four in one draw call: fewer than 30 of 38,400 pixels differ by more than 2 in 255, against more than 300 with normals that do not lean. Kept with the same stretch it is the same to the last byte as in the list. A flattened one is lit and outlined.

**Tests** also hold the words that go up, that two draws of the same values send them once, the growth of a part's bounds, the diagnostics, that values last one frame, that large values that are each a number are kept, that the buffers of the values are as large as the sets in either order of drawing, that a moved part keeps the level of where it rests, that a listed mesh whose stretch is no number is left out with its index, the stretch's bounds, no heap allocation in a steady frame of 2,700 meshes with values, that the runner shows a frame again with its values, and that every slot of the runner's table holds the function raw.blood names for it.

## Alternatives

- **The show in a vertex shader** (ADR 0049). It needs no upload, but the show is the game's code, with its own timing and randomness, and every change to it would have to be written twice.
- **Changing a set in part.** The game would keep a copy of 88 bytes a figure and send them again; bounds would have to be worked out anew. And a set would become the frame's state, which rewinding and reloading must not leave behind (ADR 0047).
- **Values in a storage buffer, read by `instance_index`.** It needs a second storage buffer in every vertex shader, which changes what a game's shader binds, and on some backends the index does not count from the first instance.
- **One float for the lift and one for the light.** Cheaper by 12 bytes a figure, but a wave that pushes forward, or a number other than the light, would need another change.
- **`scale_y` and `scale_z` with 0 for "as `scale`".** Two words fewer, but a stretch that shrinks to 0 would jump back to full size.

## Limits

- **All 16 vertex locations that every GPU has are taken.** A further value per instance needs a storage buffer.
- **Values are per mesh, for the whole set.** A draw of some parts still needs values for all of its set's meshes.
- **Bounds grow by the farthest move of a part.** One figure that jumps far makes its whole part be drawn as if all did.
- **A move does not change the level of detail** (§2).
- **`i.param` in a game's vertex shader is without the frame's values.** Use `mesh_vertex` or `param_of`.
- **A negative stretch turns a mesh inside out**, as a negative scale does. Use a mirrored mesh, or a material with `MAT_DOUBLE_SIDED`.

## Amendment of 2026-12-31: a turn for each mesh (proposed)

Not accepted by the user yet. Where it differs from the text above, this is what the code does.

- **`KeptLive` has `rot_x..w`**, a quaternion after the move, which is 1 in `rot_w` by default. The mesh turns about its own origin and the axes of the world, after the turn it was kept with: `live_rot * rot`. The renderer makes its length 1. One that is no number, or has no length, leaves the draw out as in §3. `SAUSAGE_API_VERSION` is 46.
- **The values are in the second storage buffer of the vertex shader**, 48 bytes a mesh in three rows of four floats: the move and a 0, the turn, and what is added to the numbers. The moves of shape keys (ADR 0065) use the same place. A kept mesh has no shape keys, so no draw needs both, and the last word of `Draw` says whether the values are there. No buffer of zeros is needed any more.
- **Vertex locations 14 and 15 and the third vertex buffer are free.** The first of the Limits above no longer holds.
- **Each kept mesh has its place in the set among its instance data**, in `i.own.z`. `@builtin(instance_index)` begins at the first instance of a draw on Vulkan, Metal and WebGPU, and at 0 on Direct3D 12, where SDL does not make up for it. So instances are 24 words instead of 23, also those of the list.
- **Bounds:** the ball of a part is around the middles of its meshes, not their origins. So a turn adds up to the chord that the middle of the mesh swings through, `2 sin(angle / 2)` times its distance from the origin. A figure with joints has its ball around where it stands, and a turn adds nothing.
- **Vertex shaders of a game** read `live_move(i)`, `live_rot(i)` and `live_param(i)` instead of `i.live_move` and `i.live_param`. Those that use `mesh_vertex`, `place`, `turn_normal` and `param_of` stay as they are, but have to be cooked again.
