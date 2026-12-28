# ADR 0109: Standard, Stylised and Unlit mesh materials

- **Date:** 2026-12-27
- **Status:** Accepted
- **Accepted:** 2026-12-27, by the user
- **Built:** yes
- **Builds on:** [ADR 0039](0039-gltf-cooking-and-anim-rig-bridge.md), [ADR 0041](0041-material-samplers-uniforms-and-transparent-surfaces.md), [ADR 0045](0045-render-look-post-processing-and-quality.md)
- **Amended by:** [ADR 0112](0112-procedural-textures.md) (pins tangent-space normal map Y-orientation in `shaders/pbr.part.saus.wgsl` to OpenGL / glTF 2.0 `+Y`, exposes world-normal `standard_shade`, uses geometric normals for lamp shadows, and adds normal-length + curvature specular anti-aliasing)

## Answered on 2026-12-27

1. **Default for existing projects.** Unspecified materials use Standard. Ragball selects Stylised in the app and dev runner.
2. **Model size.** glTF material groups are opt-in. Keeping the whole mesh and adding groups by material can double the geometry.

## Context

[The mesh surface](../../shaders/lit.frag.saus.wgsl) used to give everything a cel band and a sunlit rim.
A game could write WGSL, but could not ask for brushed metal or an unlit sign by describing the material.
[The model cooker](../../packages/cook/src/model.blood) keeps geometry by object or as one mesh.
Neither preserves the boundary between two materials on the same object.

## Decision

Ring 1. Platform and assets are Core, render is Optional, and cook and the CLI are Dev. The Ring 2 dev runner passes on the setting. No new native calls.
The reload tier for built-in shader changes is an engine rebuild. Model settings and images cook as assets.
The material ABI keeps its size. The first spare GPU word holds the session finish. [The constructors](../../packages/platform/src/materials.blood) use the
existing four textures, twelve floats and two reserved flag bits. Zero follows the session, including draw ID zero.
An explicit finish wins. Custom fragment shaders keep their flags, slots and existing light helper.

Standard uses metallic-roughness shading for the sun and lamps, with the existing sky blur levels for reflections.
It reads base colour and emission in sRGB, normals and packed occlusion, roughness and metallic in linear space.
A derivative tangent frame needs no extra vertex data. A collapsed UV triangle keeps its mesh normal.
Stylised exposes the cel blend, rim and highlight. Unlit skips the lights. All keep vertex glow and transparent fog.
One pipeline per existing render state suffices. The finish is uniform across a draw.

Set `render.Look { finish: .Stylised }` in the app and `finish = "stylised"` under `[dev.render]` in sausage.toml.
Use `platform.Render.add_material(platform.Standard { metallic: 1.0f32, roughness: 0.35f32 }.desc())`
for a metal in either game. The other constructors are `platform.Stylised {}.desc()` and `platform.MaterialDesc.unlit()`.

With `materials = true` in the model's .model.toml, the cooker also emits model-space meshes grouped by material,
embedded images and a JSON list. Read it with `assets.read_materials(platform.Assets.read("kit.glb#pbr/list"))?`.
For each entry call `entry.request("kit.glb", mut scope)?` before loading the scope. Once resident,
`entry.bind("kit.glb", store)?` returns the mesh and descriptor. Register the descriptor once and draw the group.
Use the same pose and transform for each group. Release the materials before dropping the scope.

## Alternatives considered

Separate pipelines would avoid a uniform branch but multiply warm-up work. Replacing the existing mesh output
would break games that attach their own shaders. A model with one material still supports the old path.

## Limits & risks

- A project may look different between development and shipping if only one default is set. Test both settings.
- The sky integral is approximate. Derivative normals can differ from baked tangents along seams.
- The importer targets UV0, shared ORM, PNG/JPEG and opaque or blended surfaces. Separate AO and alpha masking
  need more work. Images outside the model use paths relative to its folder. Samplers default to linear repeat.
- Exercise the GPU colour cases in [render_proof](../../examples/render_proof/src/color_gpu_tests.blood)
  and the grouped model fixture in [cook](../../packages/cook/src/gltf_tests.blood). Large models pay for each
  additional group at cook and load time. Steady frames reuse material uniforms.

## As built

The GPU test compares Standard with the same glTF material after cooking, loading and binding.
A custom vertex shader paired with the built-in fragment also follows the session finish.
The existing overlap test keeps Stylised because its red and blue pixel thresholds depend on the rim at grazing angles.
