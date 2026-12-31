# ADR 0041: Per-Texture Samplers, Expanded Material Uniforms, and Transparent 3D Surfaces

- **Date:** 2026-12-23
- **Status:** Accepted
- **Amended by:** [ADR 0109](0109-built-in-materials.md)
- **Refines:** [ADR 0003](0003-two-tier-gpu-and-renderer.md), [ADR 0007](0007-gpu-and-render-as-built.md), [ADR 0022](0022-vfx-particles-trails-decals.md), [ADR 0035](0035-wgsl-shaders.md)

## Context

`packages/render` ([ADR 0007](0007-gpu-and-render-as-built.md) + [ADR 0022](0022-vfx-particles-trails-decals.md) + [ADR 0035](0035-wgsl-shaders.md)) delivers a fast, zero-allocation stylized forward HDR renderer with game-authored WGSL surface shaders (`shaders/surface.part.saus.wgsl`). Auditing real stylized 3D material needs against `packages/render/src/renderer.blood` exposes three immediate constraints:

1. **Single material-wide sampler flag:** In [renderer.blood](../../packages/render/src/renderer.blood), one bit (`platform.MAT_NEAREST`) chooses `nearest` vs `linear` for *all four* texture slots (`tex_0..tex_3`), and all material textures clamp to edge. A stylized character or environment shader frequently needs a **nearest-filtered palette texture** in `tex_0` combined with **linear+mipped decals, emblems, or tiling normal/detail maps** in `tex_1..tex_3`—impossible today.
2. **Tight 4-float material uniform block:** `MaterialDesc` exposes only four floats (`p0..p3`). Stylized multi-layer materials (cel band thresholds, rim width/power, roughness/gloss, normal intensity, wear/stamp strength, secondary tint weights) must either split into redundant shaders or awkwardly bit-pack values into floats.
3. **Opaque-only 3D surfaces:** [ADR 0007](0007-gpu-and-render-as-built.md) only compiles opaque pipelines for `surface.part.saus.wgsl`. Translucent rim-lit ghost actors, volumetric light beams, glass/visors, water planes, and soft translucent 3D world markers currently have no standard 3D mesh path.

## Decision

### 1. A filter and a wrap mode for each texture

`MaterialDesc.flags` has one bit for each of the four textures and each of the two choices:

| Bits | Flags | |
|---|---|---|
| 0 to 3 | `MAT_TEX0_NEAREST` .. `MAT_TEX3_NEAREST` | nearest, else linear through the mipmaps. `MAT_NEAREST` is all four |
| 4 to 7 | `MAT_TEX0_REPEAT` .. `MAT_TEX3_REPEAT` | repeat, else clamp to the edge |
| 8 | `MAT_NO_OUTLINE` | |
| 9 | `MAT_NO_SHADOW` | throws no shadow, and still lies in the shadows of others |
| 10 | `MAT_TRANSPARENT` | |
| 11 | `MAT_ADDITIVE` | |
| 12 | `MAT_DOUBLE_SIDED` | |
| 13 and 14 | `MAT_FINISH` | built-in finish selection on surface zero only, per [ADR 0109](0109-built-in-materials.md) |
| 15 | | refused, with `material.unknown_flag` |
| 16 and up | `MAT_GAME` | the game shader's own; it was bit 8 |

The renderer has a fourth sampler, `nearest_repeat`, and picks one for each texture. The outline samples `tex_0` as the surface does.

### 2. Twelve numbers

`MaterialDesc` has `p0` to `p11`. In a shader they are `material.p`, `material.q` and `material.r`, and `material.flags` comes after them. `material.p` is what it was, so a shader that reads only that needs no change. `surface.part.saus.wgsl` also has `MAT_TRANSPARENT`, `MAT_ADDITIVE`, `MAT_DOUBLE_SIDED` and `MAT_GAME` as names; use them in place of numbers.

**A shader with a material block of its own is refused** with `shader.own_material`, which names the line and what to read instead. Such a shader compiles, and would read its flags where `p4` now is. The cooker finds a second `Material` or `material`, and anything in uniform slot 1 that does not come from the engine's part.

`COOK_VERSION` is 4, so assets are cooked again. `SAUSAGE_API_VERSION` is 7, as `MaterialDesc` goes from the game's library to the runner.

### 3. See-through and light-adding meshes

A surface shader returns linear `vec4f(rgb, alpha)`, with the color **not** multiplied by alpha. The pipeline does the rest: `platform.Blend` has `Alpha`, `Additive` and `Multiply` after `Premultiplied`. Surfaces use the first two. The 2D list, whose shaders give colors times their alpha, adds with `PremultipliedAdditive` ([ADR 0036](0036-ui-stage-transforms-canvas-and-fx.md)).

- **One form for the flags.** `add_material` settles them, and the shader sees the result. `MAT_ADDITIVE` with `MAT_TRANSPARENT` is `MAT_ADDITIVE`: adding light is a kind of see-through. Both also set `MAT_NO_OUTLINE` and `MAT_NO_SHADOW`: an outline is an opaque hull, and would fill the glass with ink. So an additive material that asks for an outline has none.
- **The built-in surface** takes its alpha from `tex_0`, times that of the vertices and of the thing's `tint` ([ADR 0055](0055-named-meshes-vertex-colors-and-own-files.md)), when one of the two is set, and is opaque as before otherwise.
- **Skinned meshes** need nothing more.
- **Fog and tone mapping.** The scene is blended in linear HDR and the display curve comes once, at the end, so added light is right without further work. The engine has no fog. A game's own must fade an additive surface by its alpha or toward black; toward the fog's color it would glow. The part file says so.

**`MAT_DOUBLE_SIDED`** goes with all of them. `Surface` has a new field, `front`, and `seen_normal(s)` gives the normal of the side that is seen; `light()` uses it. A see-through one is drawn twice, its far sides and then its near ones, so a bottle is right from every side. That costs two draw calls for each mesh, and such meshes do not share them. A double-sided solid also throws a shadow with its back to the sun.

### 4. The order

In each pane:

1. `shadow`: solid things without `MAT_NO_SHADOW`.
2. `scene`: sky, boxes, solid meshes, outlines.
3. `depth`, for decals and soft particles: solid things only. So a decal passes through glass, and a soft particle does not thin out in front of it.
4. `decals`.
5. `vfx`: see-through meshes, ribbons and particles, with the depth test and without writing depth; then debug lines.

Within the last pass, for each pane by itself:

- **Meshes** go from the farthest to the nearest. The distance is how far ahead of the camera the middle of the mesh's bounding box is. For a skinned mesh, that middle moves with the joint that holds the most weight. Equal distances keep the order of the list.
- **Ribbons and particles go between them**: a particle by its own place, a ribbon by the middle of its box. At the same distance they come after the mesh.
- What lies between the same two meshes keeps the rule of [ADR 0022](0022-vfx-particles-trails-decals.md): ribbons as given, then particles by texture. Without see-through meshes, nothing changes.

The sorted instances are uploaded once for each pane, as particles are. So neighbours in the order with the same mesh and material share a draw call.

### 5. Pipelines are made with the material

A surface can need six pipelines: solid, see-through and additive, each for one side or both; see-through ones for both sides have one for the far sides. `add_surface` makes the solid one, which also shows whether the driver takes the shader. **`add_material` makes what its flags still lack.**

- Making them all up front would be six times the work for each shader, and most shaders are only ever solid.
- Making them when they are first drawn would make a frame wait for the driver.
- Materials are loaded with a scene, where waiting is expected, and a failure has a caller to go to.

To do this a surface keeps its compiled shader until it is released. `reload_surface` makes every pipeline that the old version had, and only then lets go of the old ones. If one fails, the new ones are released and the old ones stay.

The code is in `surfaces.blood` and `pass_transparent.blood` of `packages/render`. `render.Stats` has `transparent_meshes` and `transparent_draws`.

## Evidence

- **The full frame** (`blood build examples/render_proof --release -o build/render_proof`, then `build/render_proof --load`): 1920x1080 with 4 samples, four panes, 22 figures of 30 joints and 2,013 vertices, 478 other meshes, 125 of all 500 see-through, 600 particles, 12 ribbons and 40 decals. That is 1,523 draws in 21 passes. On a GeForce RTX 3070 and a Ryzen 9 7950X, a frame takes **1.2 to 2.1 ms** from start to finish, as the mean of 600 frames in each of seven runs; five of them were from 1.3 to 1.5 ms. The CPU is what limits it: its share is the same to within 0.02 ms, so the GPU needs no more than that. Other work kept this machine busy, and single frames took up to 12 ms.
- Nothing is left out or refused. The same load on `gpu.Probe` allocates nothing in a steady frame (`packages/render/src/transparent_tests.blood`).
- **No limit in `gpu.c` was near**, so none was raised. Frames are plain arrays of any length there, and its tables take 65,535 of each resource.
- `examples/render_proof/src/transparent_tests.blood` compares pixels with the blend worked out by hand: order in opposite panes, equal distances, skinned meshes, particles and ribbons between meshes, no shadow or outline, both sides, all blends, and reloading. `build/render_proof --glass` draws them in one picture.
- The picture of `render_proof` from before this change is the same in every pixel.

## Consequences

- One draw can mix a crisp palette with smooth logos, normal maps and tiling detail.
- Ghosts, beams, glass and water work with the shaders and skeletons a game already has.
- `material.p` and the named flags mean what they did. A shader or a file that has flag bits as bare numbers must change them.

## Limits

- **Sorting is by mesh, not by triangle.** Two that cut through each other, or a very large one around a small one, can be in the wrong order. Split them, or use `MAT_ADDITIVE`, whose order does not matter among its own kind.
- **A folded see-through mesh can cover itself wrongly.** Both sides are right for convex shapes only.
- **A see-through mesh that is split by distance costs draw calls**: many small ones of different materials between many particles come to about one for each.
- **A double-sided open sheet has no outline from the front.** The outline is a hull seen from within, and a sheet has no inside.
- **Adding a material can make a pipeline.** Add those of a scene while it loads, not in the middle of play.
- **A shader cooked by hand is not cooked again by itself.** `sausage cook --shader` files from before this change that read `material.flags` have to be made again. Only `assets/` has a version. By hand, the cooker also cannot know that a shader without `#include "surface"` will be a surface, so it does not check that one's material block.
- **No picture of what is behind.** Refraction needs a copy of the solid scene, and waits until a game needs it.
- **Alpha outside 0 to 1 is not clamped**, as the scene is floating point. Keep it inside.
- **Custom vertex shaders and kept batches of thousands of instances** are for another ADR.
