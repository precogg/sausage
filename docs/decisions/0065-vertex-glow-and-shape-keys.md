# ADR 0065: Vertices That Glow, and the Shape Keys of a Mesh

- **Date:** 2026-12-24
- **Status:** Accepted
- **Refines:** [ADR 0038](0038-procedural-geometry-and-parametric-layout.md), [ADR 0039](0039-gltf-cooking-and-anim-rig-bridge.md), [ADR 0041](0041-material-samplers-uniforms-and-transparent-surfaces.md), [ADR 0046](0046-opaque-mesh-batching.md), [ADR 0047](0047-kept-meshes-and-poses-on-the-gpu.md), [ADR 0049](0049-custom-vertex-shaders.md), [ADR 0055](0055-named-meshes-vertex-colors-and-own-files.md), [ADR 0060](0060-kept-meshes-values-of-a-frame-and-stretch.md)

## Context

The first large game put two things where they do not belong.

- **Glow.** Its ground and buildings give off light of their own: windows, signs, lines. Each vertex carried its color, its alpha, how much it glows and its finish in `uv` and `uv2`, and the game's own surface shaders took them apart again. So these meshes could not have a texture, and the built-in look did not know they glow.
- **Faces.** A figure's eyes and mouth come from a `.glb` with a mesh for every face it makes: four kinds of eyes by five looks, and four mouths, each of 128 to 456 vertices, drawn as a mesh of their own on the head's joint. A face between two looks, or one that blinks while it smiles, needs another mesh. The cooker read shape keys (glTF morph targets) and threw them away.

A vertex has 60 bytes, and all 16 vertex locations that every GPU has are taken, so neither may need a new attribute.

## Use

```blood
// glow: from code, or from a float attribute _GLOW of a .glb
part.set_glow(0.8f32)                                       // or part.write_glow({ v => ... })
let lamp = platform.Render.load_mesh(part.to_gsm2()?.view_of()).raw
let paint = platform.Render.add_material(platform.MaterialDesc { p1: 2.0f32 })   // the glow three times as bright

// shape keys: named in the file, mixed by a draw
let face = platform.Assets.read("head.glb#Face")
let keys = render.shape_names(face)?                       // ["Smile", "Blink", ...], in this order
s.face = platform.Render.load_mesh(face).raw
// each frame: all weights in one list, and each draw says where its own begin
platform.Render.set_frame_shapes(weights)                  // [f32]
draws.push(platform.DrawMesh { mesh: s.face, shapes: 1u32 + first_weight_of_this_face, .. })
platform.Render.render_frame(panes, boxes, draws, joints, [], [])
```

## Decision

### 1. Glow is the fourth weight of a mesh that says so

A mesh has a flag, `MESH_GLOWS`. When it is set, the fourth of the four skin weights (a `u16` from 0 to 65,535) is how much of its color a vertex gives off, 0 to 1, and the vertex has three joints. Faces and the like seldom need a fourth joint, and the weights were already normalized numbers, so the glow costs no byte and no location. Without the flag, the weight is a weight as before.

- **The built-in surface** adds `base.rgb × glow × (1 + p1)` after the light: base is the texture times the vertex color, and `p1` of the material, 0 to 100, makes it brighter. It is added after the sun and its shadow, so a shadow does not darken it; bloom takes it as it takes any light, and fog covers it as it covers all else. The outline does not change. `p1` was refused for the built-in surface before; now `p2` and up are.
- **A game's own surface** finds it in `Surface.glow` (varying location 9), and a custom vertex shader passes `glow_of(v)` on through `mesh_vertex`. Meshes in `vertex_out` that know no glow give 0.
- **`packages/geo`** writes it: `Vertex.glow`, `set_glow`, `write_glow`. `to_gsm2` refuses a glow outside 0 to 1 (`geo.bad_glow`) and a glowing vertex with four joints (`geo.glow_with_four_joints`). `from_gsm2` reads it back.
- **The glTF cooker** reads it from a scalar attribute `_GLOW` (also `_glow` and `_Glow`; glTF wants names of one's own to begin with `_`), as a float or a normalized integer. That is what Blender exports for a float attribute on points whose name begins with `_`. Values outside 0 to 1 are cut off with `gltf.bright_glow`. A glowing vertex with four joints loses the one that pulls least, and the weights are scaled back to 1 (`gltf.glow_joints`).

### 2. Shape keys are kept in the mesh and moved on the GPU

The cooked mesh has a new version, `GSM4`. Its head has two more words, the flags and the number of keys; behind the indices come the names (a `u32` length and UTF-8, padded to four bytes) and then, key by key and vertex by vertex, how far each moves its position and its normal at a weight of 1: six `f32`, 24 bytes. A mesh that neither glows nor has keys is written as `GSM2` or `GSM3`, byte for byte as before, and those load as before.

- **The moves stay on the GPU** in a storage buffer of the mesh's own, made when it is loaded.
- **Weights come with the frame,** in one call: `platform.Render.set_frame_shapes(weights)`. `DrawMesh.shapes` is 1 + where in that list a draw's weights begin, in the order of `render.shape_names`; 0 draws the mesh as it was cooked. So there is one call for all faces of a frame, also across the table of `sausage dev`: never one a figure. The runner keeps them with the frame it shows again. Like the draws, they last one frame.
- **They go up behind the frame's joints,** in the same storage buffer: 64 zeros, for draws that give none, and then the list. The first word of a draw's instance is its mesh, which the GPU never needed; for a mesh with keys it is where its weights begin. So the instance stays 22 words, and no location is used.
- **One place moves a vertex:** `skin` in shaders/mesh.part.saus.wgsl calls `shaped` before the bones. A key moves the position and the normal, and then the bones turn them. Light, normals, outlines, shadows, depth and the vertex shaders of a game all start from it. The vertex shader binds the moves as a second storage buffer, `shape_moves`; a mesh without keys binds the joints there, which it does not read. `Draw` in the uniform gains the number of keys, of vertices and whether the mesh glows.
- **Bounds:** the ball of a draw, for panes and shadows, grows by the sum over its keys of the farthest that each moves a vertex, times its largest weight. That is never too small, and a face moves little.
- **See-through draws are sorted** by their middle moved by the average move of each key, from load, times its weight, before the joint and the stretch. A key that moves the whole mesh moves its place in the order with it.
- **Batching** is as before: draws of the same mesh and material with other weights share a draw call, as their weights are found by the instance.
- **Wrong weights are refused** where they are drawn. A draw whose weights end before its mesh's last key, or one of whose weights is no number or beyond -1000 to 1000 (§5), is left out, counted in `skipped_meshes`, and a `mesh.bad_shapes` diagnostic names it (`meshes[i].shapes` or `shapes[k]`). Other draws are drawn.

### 3. What is left out

- **Kept meshes refuse a mesh with keys** (`kept.bad`, `parts[i].mesh`): a set is the same in every frame, so one face for all would need weights per kept mesh, which ADR 0060 has no room for. A glowing mesh can be kept.
- **A clip cannot move shape keys yet.** Animated `weights` of a glTF clip are left out with the warning `gltf.morph_targets`, which says to give them from code. In `.anim`, weights would need a track kind of their own, and sampling and blending them on the CPU, and the game's faces are chosen by its state, not played. That is a later ADR, if a game needs it.
- **Weights in the file**, of a mesh (`mesh.weights`) or of the node that has it (`node.weights`), are not the mesh's shape: it is cooked at rest, and `gltf.shape_defaults` says so.
- **`extras` of a mesh is the file's own**, of any kind. Names of keys are read from `extras.targetNames` when it is a list of text; when it is anything else the keys go by their number, with `gltf.unnamed_shapes`, and a mesh without keys cooks as before whatever its extras hold.
- **Sparse targets** are read like any accessor; tangents of targets are ignored, as tangents are.

### 4. In code

`packages/geo` keeps keys with the builder: `set_shape(name, moves)?` with a `ShapeMove { pos, normal }` for each vertex, `remove_shape`, `shape_names`, `shapes_view`, and `shaped(weights)?`, the shape that a draw with those weights shows, as a mesh without keys. Every operation takes the keys along with the vertices: `merge` joins keys of the same name; `transform`, `mirror` and `subdivide_midpoint` move them; `compute_normals`, `enforce_winding` and the texture coordinates, which cut vertices apart or leave some out, give each new vertex the moves of the one it was made of.

- **`compute_normals` works out the keys' normals anew.** A key's normal move is then what turns each normal into the one that the shape at a weight of 1 gets, with the same hard and soft edges as the shape at rest. So `compute_normals(.Flat)` and then `shaped([1])` gives what `shaped([1])` and then `compute_normals(.Flat)` gives; with `.Crease` an edge that a key makes sharper than the angle stays soft. `flip` turns the keys' normals with the normals, and `enforce_winding` those of the normals it turns.
- **A merge can give more than 64 keys.** `merge` cannot fail, so `to_gsm2` refuses such a mesh with `geo.too_many_shapes` (`shapes`).
- `Vertex` keeps its `glow` in JSON; JSON from before it reads as 0.

### 5. One set of limits

The limits are in `packages/core` (shape_keys.blood), which `geo`, the cooker and the renderer all use, so a mesh that one takes the others take:

- at most `core.MOST_SHAPE_KEYS`, 64, keys a mesh, with names of 1 to `core.LONGEST_SHAPE_KEY_NAME`, 255, bytes;
- each number of a move, of a position and of a normal alike, between -1,000,000 and 1,000,000 (both refused), `core.is_shape_move`;
- each weight from -1000 to 1000 (both taken), `core.is_shape_weight`. Beyond 1 a key goes further than it was made to; at 1000, 64 keys at their farthest moves still give numbers. `geo.shaped` refuses others with `geo.bad_shape`, and a frame with `mesh.bad_shapes`.

### 6. What a cooked mesh must be, of any version

The renderer refuses, with `mesh.bad_format`, a mesh of any version (`GSM2`, `GSM3` or `GSM4`) that names more than 256 joints, which is as many as a byte can name, or that has a vertex whose place, normal or texture coordinates are no number. Before, such a file was taken and then read past the end of a table, or drew NaN. The test of the numbers costs 0.28 ms for 200,000 vertices in a release build (0.55 ms to 0.83 ms for the whole check of such a mesh); the upload of the same mesh takes longer.

## Seeing what it does

| Where | What |
|---|---|
| `render.Stats` | `shaped_meshes` (draws of the list whose meshes have keys), `shape_weights` (the weights of the frame) |
| `Session.last_error()`, `skipped_meshes` | draws whose weights are missing, no number or beyond the limit |
| `render.shape_names(bytes)?` | the names of a cooked mesh's keys |
| `sausage cook` (`ModelView`, `MeshView`) | how many keys each mesh has, and whether it glows |
| `geo.MeshBuilder.shapes_view()`, `shape_names()` | a builder's keys and their moves |

`DrawMesh` has `shapes`, and the table of the game library has `set_frame_shapes`: a game library has to be built anew. `platform.DrawCall.storage` holds two buffers.

## Evidence

**Meshes without keys cost what they did.** `render_proof` before this change and after, on an RTX 3070, run by turns under the lock of the GPU, in milliseconds: the median of each run's medians, and of the fastest run in brackets. The machine was shared, with a load average of 5 to 20.

| Bench | Before, CPU | After, CPU | Before, whole | After, whole |
|---|---|---|---|---|
| `--batch-bench`, 100,000 meshes in no order (10 runs) | 3.89 (2.84) | 3.90 (2.90) | 11.08 | 11.08 |
| `--batch-bench`, 100,000 meshes in order | 1.96 (1.81) | 1.88 (1.76) | 9.11 | 9.05 |
| `--batch-bench`, 10,000 meshes in no order | 0.296 | 0.303 | 1.16 | 1.17 |
| `--crowd-bench`, 80,000 figures in the list (7 runs) | 7.29 (6.99) | 7.09 (6.91) | 12.91 | 12.78 |
| `--crowd-bench`, 80,000 kept, with values of the frame | 1.13 | 1.11 | 7.92 | 7.90 |
| `--vertex-bench`, 40,000 kept with a vertex shader, 4 cascades | 0.077 | 0.078 | 3.34 | 3.36 |

Every other row of the three benches is as close. A first build looked up each mesh again for its first word when the list was in no order, which cost 7 % at 100,000; a frame without keys does not look now. The instance is as large as before; `DrawMesh` has one word more, which the list carries but the GPU does not.

**Pictures**, on a GPU:

- All 42 pictures of `render_proof` (the main scene, the UI, glass, loading, batches and every look of `--look all`) are the same to the last byte before and after.
- A ball with two keys, drawn with weights (1, 0) and (0.5, 0.8) and with none, is the same to the last byte as the same shapes baked with `geo.MeshBuilder.shaped` and cooked as meshes of their own: without joints and with four joints in a pose, with outlines and shadows, on two panes. The test allows a few pixels for a GPU that adds in another order.
- A mesh cooked as `GSM4` with the glow flag set, glow 0 and keys at weight 0 is the same to the last byte as the old `GSM2` mesh, posed or not.
- Glow adds exactly the vertex color as light, within 0.01 of linear light, on a ball in the sun and on one in the shadow of a roof; with `p1` of 1, twice the color.
- Weights that end before a mesh's last key leave the draw out with `mesh.bad_shapes`, in the frame after the one they were given for.

**Tests** also hold the cooked format and every way it can be cut or wrong, the names, that a vertex that glows has three joints in the shader and in the file, the words of each draw and where its weights are, the growth of the shadow ball, that kept sets refuse meshes with keys, also as the replacement of a mesh they name, that a see-through draw is sorted where its keys move it, no heap allocation in a steady frame of 2,000 meshes with keys, the glTF cooker on a face with named keys turned by its node, unnamed keys, weights in the file, a name given twice and a skinned vertex that glows, its fuzzing with cut and flipped bytes, and `merge`, `transform`, `mirror`, `subdivide_midpoint` and `shaped` in `geo`. They also hold, after a review: that a draw naming weights far past the frame's (up to `0xffffffff`) is left out and told; that a file of any version with 257 joints or a NaN in a vertex is refused, and that every damaged file the check takes also loads; the shared limits in `geo`, the cooker and the renderer; that keys follow `compute_normals` (flat and smooth), the texture coordinates, `flip` and `enforce_winding`; a merge to 65 keys; glow in JSON; extras of every kind and names of the wrong kind; weights of a node; and, through the table of the game library and the runner, weights that reach the renderer, stay with a frame shown again, go to `render_to` on their own and are refused in the frame after.

## Alternatives

- **Glow in the vertex color's alpha.** The alpha is the alpha: see-through meshes need it. And a mesh without color (`GSM2`) has none.
- **Glow as a fifth u16 or a new attribute.** No location is free, and a 64-byte vertex would change every mesh's size.
- **Glow as one number of the material.** That is what the game could not do: one mesh lights some windows and not others.
- **Shape keys blended on the CPU** into a mesh of the frame. A face is small, but a crowd of faces is a new mesh a figure and a frame, uploaded, and its batching lost.
- **Moves as vertex attributes**, as glTF has them. Each key would take two locations, and none is free.
- **Weights per instance.** The instance has no free word but the mesh's, which now says where the weights are; a fixed number of weights per instance would limit the keys to four or so and make every instance larger.
- **A mesh per face, as the game has it.** It does what it does now, but a face between two looks needs another mesh.

## Limits

- **A glowing vertex has three joints.**
- **At most 64 keys a mesh**, with a buffer of 24 bytes a key and vertex. A face of 456 vertices and 8 keys takes 88 KB.
- **A clip cannot move them** (§3), and **kept meshes cannot have them**.
- **Bounds grow by all keys at the largest weight,** so a draw with one large weight and many keys is culled as if all were at it.
- **A key does not move a vertex that came after it was set** in `geo`, and a key of a merged builder leaves the vertices of the other where they are.
