# ADR 0098: Shadows of Lamps: a Fixed Number by Quality, Kept While Nothing Moves

- **Date:** 2026-12-25
- **Status:** Accepted
- **Accepted:** 2026-12-25, by the user
- **Built:** yes
- **Refines:** [ADR 0045](0045-render-look-post-processing-and-quality.md), [ADR 0061](0061-pane-layers-and-lamp-falloff.md), [ADR 0081](0081-blueprints-and-scenes.md)

## Context

ADR 0045 says "Lamps throw no shadows". So the light of a lamp goes through tables, walls and people, and a room by lamplight looks flat. What others do, and what people say of it:

| Engine | How | Complaints |
| --- | --- | --- |
| Godot | One atlas for all lamps, cut into quarters of different sizes; a lamp moves to another size as it nears | Shadows [pop in and out](https://docs.godotengine.org/en/4.7/tutorials/3d/lights_and_shadows.html) past the limit, and [change with the angle of the camera](https://forum.godotengine.org/t/shadows-change-depending-on-the-camera-angle/125724) |
| Unity URP | One atlas, filled anew in each frame; when it is full, all maps shrink | [All shadows get coarser at once](https://docs.unity3d.com/Manual/urp/shadow-resolution-urp.html) when one lamp more comes into view, and [a warning says so](https://issuetracker.unity3d.com/issues/urp-reduced-additional-punctual-light-shadows-resolution-warnings-are-being-thrown-on-playmode-enter-slash-exit-1) |
| Unity HDRP | Maps can be kept; the game says [when to draw them again](https://docs.unity3d.com/Packages/com.unity.render-pipelines.high-definition@16.0/manual/shadow-update-mode.html) | Who forgets has old shadows |
| Unreal | Virtual maps in pages, kept until something moves in them | [Far lamps keep losing their pages](https://forums.unrealengine.com/t/distant-local-lights-keep-constantly-invalidating-their-vsms/2648907), and [many still lamps took 22 ms](https://forums.unrealengine.com/t/virtual-shadow-and-local-lights-performance/677724) where plain maps took 0.02 |
| Doom (2016) | [An atlas](https://adriancourreges.com/blog/2016/09/09/doom-2016-graphics-study) with still things kept, and moving ones drawn over a copy | |

For the shape of a map there are six faces of a cube, four of a tetrahedron, or two paraboloids. [Paraboloids bend straight edges](https://faculty.digipen.edu/~gherron/references/References/EnvironmentMapping/p103-osman.pdf) unless meshes are fine, and a tetrahedron's faces do not fit the squares of a texture. Faces of a cube are exact, and what a sixth pass costs is small when most frames draw none.

So the wishes are: a cost that is known before, no jumps, nothing for the game to remember, and nothing old in the picture.

## Decision

### 1. A lamp asks, and the quality says how many get one

`platform.PointLight` has three more fields. In a scene they are `[light] shadow`, `shadow_priority` and `shadow_near`, and `shadow = true` is 1.

- **`shadow`**, 0 to 1: how much of its light a shadow takes. 0, as before, throws none.
- **`shadow_priority`**, 1: multiplies how much the lamp counts.
- **`shadow_near`**, 0.25 m: what lies wholly within it throws no shadow. It is the lamp's own bulb and shade.

| `RenderQuality.shadows` | Lamps at once | Texels of a face, of a spotlight | On the GPU |
| --- | --- | --- | --- |
| `Off` | 0 | | 0 |
| `Low` | 2 | 256, 512 | 3 MB |
| `Medium` | 4 | 512, 1024 | 24 MB |
| `High` | 8 | 512, 1024 | 48 MB |

The size of a map never changes while the quality stays, so no shadow gets coarser when another lamp comes. The texture is made when the first lamp has a shadow, and let go of 120 frames after the last.

### 2. Who gets one: those that light the most of the view

A lamp counts by the part of the view it lights, times its priority; the pane where that is most decides. Its brightness does not count, so a flame that flickers takes no shadow from anybody. The first half of the places have their shadow whole. In the other half a shadow is the fainter the nearer its lamp is to the best one left out, as ADR 0045 does with the lamps of a pane. So a shadow is at nothing when it changes hands. The choice depends on this frame alone, so a replay shows the same.

### 3. One texture, and a map is drawn only when something in it changed

A place in the texture has six tiles, for the faces of a cube along the axes of the world. A spotlight of up to 60° from its middle has one map over four of them; a wider one draws the faces that its cone reaches.

Each frame, the renderer adds up a print of everything that throws a shadow into each face: mesh, place, pose, shape weights, moves of kept meshes. A face whose print is that of its map is not drawn. This needs no word from the game, and nothing says "still": what does not move is still.

- A thing that moves costs the one or two faces it is in, and a lamp that is carried costs its own.
- The energy and color of a lamp, a smaller radius, and the color of things cost nothing. A lamp that leaves the view and comes back finds its maps, if nobody else needed the place.
- Things that a map has no texel for, or that no lamp reaches, are left out of it.
- A vertex shader of the game's own may read the whole frame, so its things count as changed when the frame's values do, and always when it reads textures.
- See-through things and those with `MAT_NO_SHADOW` throw none. All receive them.

There is no split into still and moving things as in Doom, and maps are never put off to a later frame, which would leave old shadows in the picture.

### 4. The same soft edge as the sun's

The filter is that of the sun (`shaders/shadow_filter.part.saus.wgsl`), with `Shadows.softness`. A place is moved out along its normal by what the filter reaches at that distance, more on slanted surfaces, and a thousandth of the way toward the lamp against rounding.

*Found:* at the edge of a wall, MSAA lit the middle of a pixel, which may lie behind the next wall. Every corner of a room had a dotted dark line. `world` is now taken at the centroid, a place that the triangle covers. The sun's shadows read the same place.

### 5. Seen from outside

`Session.lamp_shadows()`, `lamp_shadows` in `state.json` under `sausage dev`: for every lamp its state (`NotAsked`, `QualityOff`, `Unseen`, `Crowded`, `Fading`, `Whole`), why, its strength, its maps, those drawn in this frame, and the things in its reach. `LampShadowView.lines` draws its reach, green, yellow or red. The trace has `render.lamp_shadows` and `render.lamp_maps_drawn`. When more ask in view than there is room for, the warning `render.lamp_shadows_crowded` says how many, and what to do.

## Checks

- `examples/render_proof/src/lamp_shadow_gpu_tests.blood`, on the GPU:
  - A room with ten boxes around a lamp, four views, nine shapes of lamp, two qualities: every pixel is lit or dark as rays on the CPU say, but for at most 160 of 40,960 at edges.
  - An empty room is the same with and without shadows, for three qualities and six lamps, but for at most 40 pixels in corners.
  - After each of 60 changes to lamps, boxes, meshes, poses, shapes and kept meshes, the picture from kept maps is that from new ones, to the byte; and changes that no shadow shows draw no map.
  - Past fourteen lamps the shadows never jump: at most 418 in the sum of all pixels from frame to frame, and 5403 without the fade.
- They fail when the feature, the print, the bias or the centroid is taken out; each was tried.
- `packages/render/src/lamp_shadows_tests.blood`: the states and the warning, no pass and no texture when off, no allocation in a still frame or one that draws maps, flames, and a texture that cannot be made.
- `blood run examples/render_proof -- --lamps all`: 16 pictures of a room and of the road of ADR 0045.
- `--lamp-bench`: the road by night with 40 lamps, 1920x1080, RTX 3070, ms of a frame (the best of three runs or more, as others used the GPU at times):

| | GPU | Maps drawn |
| --- | --- | --- |
| Before this ADR | 2.45 | |
| No lamp asks | 2.53 | 0 |
| Low, Medium, High; nothing moves | 2.57, 3.20, 3.48 | 0 |
| High; one person walks | 3.52 | 5 |
| Low, Medium, High; every lamp moves | 2.61, 3.33, 3.73 | 12, 24, 48 |

Other work used the processors (a load of 32 to 44), so times of the program are rough: about 0.1 ms more for eight still lamps, and 0.4 to 0.6 ms more when all of them move.

## Limits

- What costs is reading the maps, not drawing them: about 0.1 ms for each lamp whose light covers much of the picture.
- With no lamp that asks, a frame does no work for shadows, but the surface shaders are longer. In the bench that is 0.04 to 0.08 ms.
- At `High`, 3 m from a lamp, a metre is 82 texels wide, and 6 m away 41. Thin things far from a lamp have coarse shadows.
- A lamp is a point: its shadows are as sharp far from a thing as near it. `Shadows.softness` is one for all.
- A long lampshade or a post right under a lamp shades it, as `shadow_near` does not hold it. Give it `cast_shadow = false`.
- A crowd that moves in the light of eight lamps draws up to 48 maps in every frame.
- Particles, decals and glass throw no shadow, as with the sun.
