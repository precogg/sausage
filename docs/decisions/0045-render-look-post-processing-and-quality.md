# ADR 0045: The Look of a Frame — Sky, Fog, Shadows, Occlusion, Post-Processing, and Render Quality

- **Date:** 2026-12-23
- **Status:** Accepted
- **Refines:** [ADR 0003](0003-two-tier-gpu-and-renderer.md), [ADR 0007](0007-gpu-and-render-as-built.md), [ADR 0022](0022-vfx-particles-trails-decals.md), [ADR 0035](0035-wgsl-shaders.md), [ADR 0041](0041-material-samplers-uniforms-and-transparent-surfaces.md)

## Context

The renderer draws a linear HDR scene and then cuts it off at white. There is no display curve, grade, fog, sky picture, bloom, occlusion or depth of field. It has one shadow map of 60 m at most, a far plane fixed at 200 m, and 4 samples per pixel or 1. `options.VideoOptions` has settings for anti-aliasing, shadows and render scale, and nothing reads them.

The first large game on the engine works around all of this:

| Missing | What the game does |
|---|---|
| A far plane beyond 200 m | It draws a stadium at a tenth of its size. |
| A sky picture | It draws a large ball, seen from within. |
| Fog, tone curve and grade | Every surface shader does its own, with the exposure and the saturation in the parameters of each instance. |
| The time in a shader | It puts the tick into an integer of each instance. |
| Shadows switched off | It has each material twice. |
| Shadow cascades, ambient light by direction, occlusion, bloom | It does without. Its earlier version in Godot has them all. |

Two things were already right, and shape the answer: `gpu.Graph` gives transient textures from a pool, and depth is drawn a second time with one sample per pixel when a decal needs it.

## Decision

### 1. Two halves: what a look asks for, and what the machine can afford

| | Type | Set with | Lasts |
|---|---|---|---|
| The world | `platform.Environment`: `Sky`, `Fog`, `Shadows`, `Occlusion`, `Outlines`, the time, four vectors of the game's own | `Render.set_frame_look(world, post)` | one frame |
| The camera | `platform.PostProcess` | the same call: none, one for all viewports, or one for each | one frame |
| Lamps | `platform.PointLight` | `Render.set_frame_lights(lights)` | one frame |
| The machine | `platform.RenderQuality` | `Render.set_quality(quality)` | until it is set again |

- **Something is drawn only when both halves want it.** A look asks for bloom, and the quality allows it. So a venue does not know about handhelds, and a settings menu does not know about venues.
- **All of it is off by default, and what is off costs nothing:** no pass, no texture, no draw call. A game that sets nothing gets the picture it had, but for three things: slanted textures are sharper (anisotropy 8), what lies between 200 m and 1000 m shows, and an outline is as many pixels wide in every direction and thins out by how far off the lens makes a figure look.
- **Looks last one frame**, as the light of ADR 0007 does. Going back in time, a reload or a replay cannot leave the wrong one behind, and a hit flash needs no cleaning up.
- **They are plain values.** `look.lerp` goes from one to another, and a replay camera's look is the venue's with a few fields changed.
- **Each viewport may have its own camera look.** A replay pane has depth of field and grain next to three live panes that have none.
- **The renderer has no clock.** `Environment.seconds` is the game's time, and seeds the grain. The same frame gives the same picture, in tests and in replays.
- What is out of range is refused with `render.bad_look`, which names the field. No shader gets a NaN.

### 2. Depth goes from 1 to 0

`Camera` has `near` and `far`, 0.1 and 1000 m unless set. The near plane has depth 1, the far plane 0, and nearer is greater. Perspective crowds distant depths together near 0, which is where a float is finest, so the two cancel out. At 1,500 m, two surfaces 5 cm apart are still told apart. `PipelineDesc.depth_compare` picks the comparison. Shadow maps are orthographic and gain nothing, so they stay as they were.

### 3. Depth first, and then one pass for the scene

```
depth        every solid thing, one sample per pixel        when something reads it
occlusion    ambient occlusion and contact shadows, blurred when wanted
shadow       one pass for each cascade                      for each pane
scene        solid, creases, outlines, decals, fog, sky,    for each pane; the last resolves
             see-through, ribbons, particles, lines
post         depth of field, shafts, bloom, grade,          when wanted
             FXAA, upscaling, sharpening
output       the picture, then the UI at the screen's size
```

- **Occlusion comes before the light, not after it.** The usual way darkens the finished picture, which also dims sunlight, lamps and glowing things. Here a surface reads the occlusion while it is lit: it takes from the ambient light only, and the contact shadow from the sun only. It also works with multisampling without a resolve in the middle of the frame.
- **Decals, fog and see-through things are now in the scene's pass.** They had passes of their own because the depth they read was drawn after the scene. A frame with all three stores and loads its multisampled target once instead of three times.
- **The sky comes after the solid things and the fog**, at the far plane. Its shader runs only where it is seen, and it takes back what the fog did to samples of the sky at the edges of things.
- **Fog is two draws in that pass**, from the depth. At the edge of a thing they split the samples of a pixel into those before and those behind, so there is no halo. Whatever writes depth is in it without its shader knowing. See-through things write none, so the built-in ones fade themselves, and a game's shader calls `fogged(color, world)` or, for added light, `fogged_light(color, world)`, which goes to black and not to the fog's color.
- **Occlusion is found for each pixel or for each 2x2,** as `RenderQuality.occlusion_size` says. `Auto` takes each pixel with `High` in a scene of up to 1440 lines.
- **No compute shaders.** All of this is triangles that fill a pane.

### 4. What a shader may read

`frame` has the camera, the time (`frame.time.x`), the game's vectors (`frame.game`), the sky, the fog and the lamps. `sun_view_proj` is gone, as there may be four of them; use `sun_visible`. Surfaces have two more textures, `occlusion_map` and `sky_map`, in slots 5 and 6. They come from the engine's parts. A game's shader that calls `light` or `stylised_light` gets occlusion, the sky's light and lamps without a change. One that lights itself calls `ambient_light(n)`, `occlusion_at(world)`, `lamp_light(...)` and `sky_reflection(direction, roughness)`. Each lamp has its own falloff and specular since [ADR 0061](0061-pane-layers-and-lamp-falloff.md).

Shaders have to be cooked again, so `COOK_VERSION` goes up, and so does `SAUSAGE_API_VERSION`.

### 5. Sky and its light

`SkyKind` is `Flat`, `Gradient` or `Panorama`. A panorama is an ordinary texture. When a new one is used, three small passes make `sky_map` from it: the light that arrives from above and from below, a sharp copy and four ever more blurred ones for reflections. It is kept until the panorama changes. A small or strongly bent mirror reads a blurred copy, so it does not flicker. `Sky.ground_light` weakens what comes from below, as a green field otherwise tints everything on it.

### 6. Shadows

Up to four cascades lie in one texture, as tiles of 2048. `Shadows.distance` turns them on; at 0 there is the one map around what the camera looks at. `High` has four. `Medium` has two and reaches to `split_3`, and `Low` has one and reaches to `split_2`, so that near shadows stay sharp on a weak machine too. Each cascade is a sphere around its part of the view and moves in whole texels, so that edges do not crawl. The number of cascades and the reach are uniforms, so changing them from frame to frame makes no pipeline and no stall. From `Shadows.relaxed_from` on, 0 being nowhere, whole cascades cost less: one comparison instead of the soft filter, and what moves in them is drawn in every second frame, or every fourth with more than two panes. Only a game knows where its shadows stop mattering, so none are relaxed unless it says so, and the first two never are. Contact shadows find what is too small for a texel by walking a few steps through the depth toward the sun.

### 7. Post-processing

- **Curves:** `Filmic` (Hable, as Godot has it), `Neutral` (Khronos), `Agx`, `Aces`, or none. There is no single right one: AgX turns saturated yellow to mustard, which is wrong for a team's colors and right for a moody street.
- **Grade:** exposure, white balance, brightness, contrast, saturation, lift, gamma, gain and a table of colors as a PNG strip.
- **Bloom:** six halvings at 1080 lines, and more for more lines or a streak, with a weighted first step, so that one bright pixel does not flicker, and back up. A glow is as wide at every resolution, render scale and size of pane. `bloom_streak` stretches it from left to right.
- **Depth of field, sun shafts, vignette, grain, chromatic aberration, flash and dither.**
- **Every effect stays in its pane.** A bright pane does not glow into its neighbour. Where panes lie over each other, bloom does them one by one.
- **FXAA, and FSR 1** for a scene smaller than the screen. FSR 1 needs one picture and no motion vectors, so it has no ghosts. The UI is always drawn at the size of the screen.

### 8. Text files

`packages/look` (Ring 1, no FFI) reads and writes `.look.toml`, which has the same fields as the structs, and has `lerp` and seven presets. It uses the renderer's own checks, so the two cannot come to differ. `options.VideoOptions` has what players choose, and `VideoOptions.quality()` makes the `RenderQuality`. `msaa` is now `anti_aliasing` and `shadow_quality` is `shadows`; old files still load. The game calls `fit_to(graphics_caps())` and `set_quality` itself.

### 9. Seeing what it does

`PostProcess.view` shows depth, normals, occlusion, contact shadows, cascades, bloom, clipping or, since [ADR 0046](0046-opaque-mesh-batching.md), batches instead of the picture. `Session.describe()` lists the passes, and `render.Stats` has the samples per pixel that the GPU gave.

## Evidence

**Cost.** `render_proof --look-bench`, a small village with 40 lamps, on an RTX 3070 with 4 samples per pixel. Milliseconds a frame, waiting for the GPU after every tenth; the median of 300 frames.

| Look | 1920x1080 | 2560x1440 |
|---|---|---|
| Everything off | 0.48 | 0.63 |
| Panorama sky | 0.50 | 0.72 |
| Fog, by distance / by height | 0.59 / 0.60 | 0.94 / 0.94 |
| Four cascades | 0.78 | 1.19 |
| Four cascades and contact shadows | 1.26 | 2.05 |
| Occlusion | 1.36 | 2.29 |
| Creases | 0.80 | 1.25 |
| Bloom | 0.57 | 0.87 |
| Depth of field | 0.83 | 1.38 |
| Filmic / grain, vignette and aberration | 0.48 / 0.52 | 0.69 / 0.78 |
| 40 lamps | 0.75 | 1.20 |
| 8 samples / FXAA / 67 % with FSR 1 | 0.57 / 0.44 / 0.45 | 0.85 / 0.66 / 0.66 |
| **All, at `Low` / `Medium` / `High`** | **1.16 / 2.28 / 2.97** | **1.92 / 3.82 / 4.91** |

`render_proof --load`, the load of ADR 0041, takes 1.18 ms a frame, and 1.20 ms with the renderer before.

**The first large game**, unchanged, with its eight venues from two cameras each: between 1 % less and 6 % more time a frame, and at most 1.7 % of the pixels visibly different. Those are the sharper textures, and a strip of shallow water that the depth of before had lost.

**Tests:** 1069 pass, 95 of them new. They hold the curves against known values, each pane apart from its neighbours at odd sizes, every edge of the picture at uneven render scales, shadow edges still while the camera moves, no heap allocation and no new texture in a steady frame with everything on, and nothing left behind after 200 changes of quality. `render_proof --look all FOLDER` draws every effect.

## Alternatives

- **Temporal anti-aliasing, FSR 2 and up, and motion blur** need motion vectors from every shader, also the game's, and they smear fast small things. Not now.
- **Occlusion over the finished picture** needs no change to surfaces. It dirties highlights, and with multisampling it needs a resolve in the middle of the frame.
- **Exposure that adapts by itself** makes a hand-tuned look change when the camera turns to dark grass. A game that needs it can drive `exposure`.
- **A post-process stack that games add passes to** is a promise about the order and the formats of the renderer's insides. `gpu.Graph` is there for a game that needs its own.

## Limits

- **It ran on Vulkan with one GPU from NVIDIA** and in part on a software driver. Metal and Direct3D 12 get the same shaders and have not been tried.
- **Multisampling is resolved before the curve**, so the edge of something very bright stays jagged. SDL's GPU interface cannot read single samples, which a better way would need.
- **Decals, particles and see-through things of the engine are not lit**, as in ADR 0022, and look bright at night. Lamps throw no shadows (since [ADR 0098](0098-lamp-shadows.md) those that ask do), and at most 32 reach a pane.
- **Occlusion** shows faint streaks on narrow faces seen from the side, and reaches a quarter of the pane's height at most.
- **`softness`** ends at 8, on `Medium` at 2 and on `Low` at 1.
- **Without multisampling, lines thinner than a pixel break up.** FXAA cannot bring them back.
- **Panes over each other share one scene.** The blur of the lower one can take in what the upper one shows.
- **The readable depth has no outlines.** The outline of a thing out of focus vanishes.
- **Dither alone makes no pass.** A smooth sky with no other effect can show steps.
- **`stylised_light` finds its place through `sun_visible`.** A shader that does not call it gets neither lamps nor occlusion from it.
