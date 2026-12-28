# ADR 0055: Meshes by Name, Vertex Colors, Files of a Game's Own, and JPEG

- **Date:** 2026-12-24
- **Status:** Accepted
- **Refines:** [ADR 0017](0017-asset-files.md), [ADR 0038](0038-procedural-geometry-and-parametric-layout.md), [ADR 0039](0039-gltf-cooking-and-anim-rig-bridge.md), [ADR 0043](0043-show-and-data-assets.md), [ADR 0049](0049-custom-vertex-shaders.md)

## Context
The first full game needed scripts of its own in front of `sausage cook`. A `.glb` came out as one mesh, so a file with twenty parts was split by hand. Colors of vertices were dropped, so they travelled in other fields. A file of a kind the engine does not know could not be read, so it was dressed up as a `.mesh`. Photos were converted to PNG first.

## Use
```blood
let post = platform.Render.load_mesh(platform.Assets.read("kit.glb#Post")).raw      // one mesh, by its name in the file
let level = platform.Assets.read("maps/one.data.json")                              // a file of the game's own, byte for byte
let wall = platform.Render.load_png(platform.Assets.read("wall.jpg"), true, true)   // a photo
let b = geo.MeshBuilder.from_gsm2(platform.Assets.read("kit.glb#Post"))?            // the same mesh, to build with
```
```toml
# assets/kit.model.toml, for kit.glb
meshes = "parts"    # only by name; "whole" is only as one. Without it there are both
```

## Decision
1. **What follows the `#` of a model is a part of it.** `#anim` and `#sockets` are as before, and any other name is a mesh. It is a `Kind.Mesh` like all others, so scopes, stand-ins, caching, packing and hot reload need no rule for it.
   - **The name is that of the node,** which is the object in Blender. A node without one goes by its mesh. It may hold any character: only the part before the `#` is a path.
   - **Turned and scaled as in the file, with its own origin at 0.** Where a part stands in the kit says nothing about where the game wants it. In a file with a skeleton it stays with the bones, so `read("hero.glb#anim")` moves it.
   - **Children are not in it.** Each has its own name.
   - Two of one name: the first is read, and `gltf.same_name` says so. One called `anim` or `sockets` is only in the whole (`gltf.reserved_name`).
2. **Every vertex on the GPU has a color,** four `u16`, linear, with alpha. So one set of pipelines draws all meshes.
   - **A file has them only when one is not white.** That form begins with `GSM3` and has 60 bytes for each vertex. `GSM2`, with 52, is still written and read, and gets white when it is loaded.
   - 16 bits are what modelling programs export, and hold linear light without steps in the dark. The cooker takes `COLOR_0` with three or four parts, of any type. What is outside of 0 to 1 is cut off (`gltf.bright_colors`).
   - The built-in surface multiplies its picture by the color, alpha too where it is seen through, and so does the outline. A game's surface has it as `s.color`, and a vertex shader as `v.color` and `out.color`. `vertex_out(...)` keeps its arguments and makes it white.
   - In `packages/geo` a color is a `core.Color`, as everywhere in code: `set_color`, `write_color`, `Vertex.color`. New vertices between two get the color between.
3. **`NAME.data.EXT` is a file of the game's own,** with any ending. It is `Kind.Data`, as the text files of effects are, and is never changed. `.json` and `.toml` are read once while cooking, and `.txt`, `.csv` and `.tsv` have to be UTF-8, so a mistake is told when the file is saved. What it means is the game's business.
   The word in the name is there on purpose. Without it, notes and working files would ship with the game, and a wrong ending could not be told from a new one. The diagnostic for `level.json` says what to call it.
4. **`.jpg` and `.jpeg` are cooked into PNG,** and keep their names. So a game has one kind of picture to load, and a broken photo is found on the machine of the person who saved it. The turn that a camera notes in the file is applied.
5. **A program holds the same bytes once,** whatever number of names they have. A model with one mesh at its origin has two names and costs nothing more.

6. **Each thing has a tint** (added 2026-12-25). `DrawMesh.tint` and `KeptMesh.tint` are one sRGB color as `0xRRGGBBAA`, which `core.Color.packed` makes. `platform.NO_TINT`, white, is the default.
   - **The vertex shader multiplies it into the color of the vertex,** in linear light. So `s.color` is both, and picture x vertex color x tint is what the built-in surface lights, its glow gives off and its outline darkens. A material has no color of its own; its `tex_0` is that. Depth and shadows do not look at it.
   - **Its alpha is multiplied too,** and counts as that of the vertices does: with `MAT_TRANSPARENT` and `MAT_ADDITIVE`, and not in a solid material.
   - **White is left out by a test and not multiplied,** so a picture without tints is the same to the byte.
   - **Why a field, and not `inst_0`:** those words are the game's, and many give other numbers in them to the built-in surface.
   - It shares location 9 with `first_joint`, as all 16 are taken. A game's own vertex shader that read `i.first_joint` reads `i.own.x`. An instance has 92 bytes, not 88, and `SAUSAGE_API_VERSION` is 34.
   - **A game's surface that does not read `s.color` shows no tint.** The cooker does not warn: it can see that a shader never reads `s.color`, and not whether the game hands the tint over in another way, as in `inst` or `param`. The guide and `surface.part.saus.wgsl` say it. `vertex_out(...)` makes the color white as before; `color_of(v, i)` gives it back.

## Measured
Seven files of the first full game, cooked from nothing in 0.24 s on one machine:

| File | What came out |
|---|---|
| a kit of 281 parts, 126,174 vertices | 7.3 MB as one mesh, and each part by its name |
| 57 figures with colors | 1.3 MB as one, and each by its name |
| a photo of 139 kB, and one of 183 kB | PNGs of 571 kB and 684 kB |

## Limits
- **8 more bytes of GPU memory for each vertex** of every mesh, also those without colors.
- **A kit is in the program twice,** as one mesh and in parts. `meshes = "parts"` leaves out the one.
- **A model that had `COLOR_0` all along** now shows it. Remove the colors in the modelling program if they were left there by accident.
- **Only the first set of colors** is read.
- **Where a part stood in the file is not told.** An empty at that place is a socket and tells it.
- **A photo grows,** as PNG loses nothing: cooked ones take several times the space. Keep large ones few until there is a compressed form for the GPU.
- Color profiles in a photo are ignored, and it is taken as sRGB. `.webp`, `.exr` and others are refused with the advice to save them as PNG or JPEG.

## Verification
- `packages/assets`: names and their files, the nearest part for a wrong one, a pack with shared bytes.
- `packages/cook`: parts of a kit and of a skinned figure against the whole, to the byte; colors of every form, and none; the eight ways to hold a camera in both orders of bytes; photos that are cut off; every ending of a game's own file, right and wrong.
- `packages/geo`: colors through a mesh and back, and broken bytes.
- `examples/render_proof/src/color_gpu_tests.blood`: from files in a folder to a GPU, a painted mesh looks as one with a picture of the same color, solid, seen through, with its outline and with a vertex shader of the game's own.
- `tint_gpu_tests.blood`, beside it: a tinted ball and one without in one draw, from the list and kept, against a picture of that color; a tint with vertex colors and a picture.
