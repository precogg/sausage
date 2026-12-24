# ADR 0007: `gpu` and `render` as Built, and the Shader Contract

- **Date:** 2026-12-23
- **Status:** Accepted
- **Refines:** [ADR 0003](0003-two-tier-gpu-and-renderer.md), [ADR 0006](0006-native-backends-as-built.md)
- **Settles:** "Shader Authoring & Binding Convention" in ARCHITECTURE §8

## Context
After ADR 0006 the whole look of the engine (passes, lights, outlines, UI) was 900 lines of C inside `sdl3`. A game could not bring a shader without changing that C.

## Decision
1. **C runs frames; Blood decides what is in them.** `platform.Gpu` creates resources and takes a whole frame in one call: arrays of passes, draws, texture binds, buffer writes, and one block of data words. The C side (`packages/sdl3/csrc/gpu.c`) has no idea of a mesh or a light.
2. **Two layers of checking, for two readers.** `gpu.Graph` finds mistakes in the author's terms, by pass name, and submits nothing: reading what no pass drew, drawing to what is being read, a pipeline for other targets, a wrong number of textures. The C side repeats only what memory safety needs, and leaves out a bad draw. It takes index values on trust; `render` checks them once, when a mesh loads.
3. **What a pass keeps follows from later passes.** Authors say what a pass starts with. The graph works out whether its result is stored, and pools the textures that live for one frame.
4. **`platform.Render` is the high-level contract** that `platform.Gpu` used to be. `render.Live` implements it over any `platform.Gpu`, including `gpu.Probe`, which needs no GPU.
5. **A game's shader is a surface**, a fragment shader for meshes. It includes `shaders/surface.part.saus.wgsl`, which fixes everything it can see:

   | Slot | What | From |
   |---|---|---|
   | uniform 0 | camera, sun, ambient, sky | the renderer |
   | uniform 1 | `material.p`, `.q` and `.r` (four floats each), `material.flags` | `MaterialDesc` |
   | texture 0 | shadow map | the renderer |
   | textures 1 to 4 | `tex_0`..`tex_3`, white when unset | `MaterialDesc` |
   | `Surface` | position, normal, two uvs, `inst` (4 uints), `param` (4 floats) | the mesh, `DrawMesh` |

   A shader may use less. One that asks for more is refused with `shader.interface`.
6. **Counts come from the compiled code.** The cooker (`packages/cook/src/shader.blood`) stores them in front of the SPIR-V. It counts binding slots, not used resources: a shader that reads only slot 4 needs 5 in SDL_GPU. The language and its compiler are those of [ADR 0035](0035-wgsl-shaders.md).
7. **Colors are sRGB everywhere outside shaders**, `core.Color` included. Shaders work in linear light. A target from `add_target` is an sRGB texture, so a material that samples it gets linear light too.

## Evidence
- The `native_backends` frame from the C renderer and from this one differ in 5 of 518,400 pixels.
- A frame of 1,000 boxes, 500 meshes and 2,000 UI quads takes 116 µs of CPU time in a release build, and a steady frame allocates nothing in Blood (`packages/render/src/render_tests.blood`).
- `examples/sandbox_render_graph` draws a very different look (moving vertices, blending, bloom) with `gpu` alone.
- `examples/render_proof` draws with a game's own shader, reloads it, and shows a rendered texture in the UI.

## Limits
- **A NaN from a shader spreads.** With multisampling, a value read just past a triangle's edge can leave its range, turn into NaN in a `pow` or `sqrt`, and grow into black squares when a later pass blurs it. Mark such inputs `centroid` or `saturate` them; the graph cannot see it.
- **Vulkan and SPIR-V only**, tried on Linux only.
- **Surfaces cannot move vertices.** They can be seen through since [ADR 0041](0041-material-samplers-uniforms-and-transparent-surfaces.md). Custom vertex shaders and compute come when a game needs them; `gpu` can already do the first.
- ~~**Neighbouring draws merge; distant ones do not.**~~ Opaque meshes share a draw call wherever they are in the list since [ADR 0046](0046-opaque-mesh-batching.md).
- **The outline darkens `tex_0`**, whatever the surface shows. A surface that ignores `tex_0` gets a grey outline; `MAT_NO_OUTLINE` turns it off.
- **Meshes, materials and surfaces are never unloaded** before the session closes. `sausage dev` can replace a mesh, a texture or a surface under its id.
- **Watching shader files is not here.** `reload_surface` is the seam, and `sausage dev` calls it: see [ADR 0017](0017-asset-files.md).
