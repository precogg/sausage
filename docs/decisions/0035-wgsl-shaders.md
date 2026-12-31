# ADR 0035: Shaders in WGSL, Compiled in Blood

- **Date:** 2026-12-23
- **Status:** Accepted
- **Refines:** [ADR 0002](0002-hot-state-and-checkpoint-spine.md), [ADR 0003](0003-two-tier-gpu-and-renderer.md), [ADR 0007](0007-gpu-and-render-as-built.md), [ADR 0017](0017-asset-files.md)

## Context
Shaders were HLSL, compiled by SDL_shadercross. That builds DXC, a fork of clang: a long native build per machine, which most people avoided by committing a `.cooked` file next to each shader. [`bnaga`](https://github.com/Joseluk/bgpu/tree/main/pkg/bnaga), a port of naga, compiles WGSL and GLSL to SPIR-V in pure Blood, with no capabilities and no FFI. It does not read HLSL.

## Decision
1. **Shaders are WGSL.** GLSL gave the same picture, but WGSL's errors point at the word that is wrong, and `@fragment` or `@vertex` in the source says what a shader is, so its name need not.
2. **`bnaga` is a dependency of `packages/cook`,** pinned by tag, commit and hash in `package.lock`. So the compiler is in `sausage`; nobody builds or installs one, and no game links it. `.cooked` files and `tools/build_deps.py --shadercross` are gone.
3. **Files are `.saus.wgsl`: WGSL with two additions** (`packages/cook/src/saus.blood`), and no others until something needs them:

   ```wgsl
   #include "surface"
   @slot(5) var<uniform> mine: Mine;
   ```

   - **`#include "name"`** adds `name.part.saus.wgsl`, from next to the shader or from the engine's `shaders/`, once however often it is named. WGSL reads declarations in any order, so parts are put behind the shader. The whole file name works too.
   - **`@slot(n)`** stands for `@group` and `@binding`. Uniforms, storage buffers, textures and samplers each count from 0, and a texture shares its number with its sampler. SDL_GPU wants a set that depends on the stage, and a texture and its sampler under one binding, which WGSL forbids. The cooker gives the compiler unique bindings and maps them to SDL's in the SPIR-V. So a part works in both stages, and the compiler's own checks stay on.
4. **Errors are in the author's lines and columns,** in the file they wrote, parts included. What the additions can get wrong has its own diagnostic: `shader.unknown_directive`, `two_kinds`, `bad_include`, `part_place`, `part_name`, `no_part`, `bad_slot`, `raw_binding`, `slot_taken`, `unsupported`, `entry_point`.
5. **One file, one shader,** with any name for its entry function. `box.vert` and `box.frag` in names are for people.

## Evidence
Pictures by the HLSL and by the WGSL shaders, on one machine (Windows, Vulkan):

| | Pixels that differ |
|---|---|
| Ragball, 120 ticks | 0 of 921,600 |
| `render_proof`, with lines, the missing surface and bordered quads added | 0 of 518,400 |
| `sandbox_render_graph`, six frames | 1 of 1,450,048, by 1 of 255 |

The decal, ribbon, particle and glyph shaders of ADRs 0015 and 0022 were ported at the merge. On Linux (Vulkan, RTX 3070), a picture with 60 of each in every blend mode, soft, stretched, outlined, glowing and shadowed, differs from the HLSL one in 168 of 518,400 pixels, by at most 2 of 255.

A shader made different on purpose shows up in the same comparison. A saved shader is in the running game after 51 ms in the median of 50 edits (`examples/dev_proof -- --assets`).

## Limits
- **SPIR-V only,** as before. `bnaga` can write HLSL and Metal, but `packages/sdl3` asks for a Vulkan device.
- **Some valid WGSL is refused:** `mix(80.0, 10.0, 0.5)`, where no argument has a type. Give one a type, as in `80.0f`. The diagnostic says so.
- **The code is not optimised.** The SPIR-V is up to 1.9 times as large as DXC's and leaves that work to the driver. GPU time was not compared.
- **A new version of `bnaga` needs a new `COOK_VERSION`** in `packages/cook/src/kinds.blood`, or shaders that did not change keep their old code. Run `tools/build_shaders.ts`, and again with `--examples`.
- **A shader that nothing touched is not looked at again** when a part with an engine part's name appears next to it. The next edit reports it.
