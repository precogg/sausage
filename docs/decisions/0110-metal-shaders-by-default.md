# ADR 0110: Metal Shaders by Default

- **Date:** 2026-12-27
- **Status:** Accepted
- **Accepted:** 2026-12-27, by the user
- **Built:** yes
- **Builds on:** [ADR 0035](0035-wgsl-shaders.md), [ADR 0089](0089-content-packs-vfs-and-streaming.md)
- **Amends:** [ADR 0069](0069-shaders-for-direct3d-12-and-metal.md), decision 9 and what is cooked when a game's manifest does not say; [ADR 0089](0089-content-packs-vfs-and-streaming.md), 4.2, in which files count for the simulation
- **Amended by:** [ADR 0114](0114-web-stack.md) (adds `wgsl` to `cook.Formats` and default cooked formats, adds `SGS3` `discards` metadata, and strips shaders per target's GPU ingredient)

## Open questions

1. **Cook Metal's code on every system, or only on a Mac?** *Answered on 2026-12-27:* on every system while a game is made, and in a release only what its system can use.

## Context

ADR 0069 taught the cooker to write MSL, Metal's language, beside SPIR-V, and left it out unless asked: it more than doubles the engine's file of shaders, "for drivers that are not proven". So a checkout on a Mac had nothing to give Metal, a game had to know of `[shaders] formats`, and one with shaders of its own and no such line was refused there (`shader.formats_differ`).

On 2026-12-27 Metal ran for the first time, on a runner of GitHub (macOS 15.8.3, a virtual Apple M2 Pro), by `bun tools/mac.ts check`:

- `render_proof`, `--glass` and `--look all` ended well, with `"driver":"Metal"`, without a window.
- Their 41 pictures were compared with those of Vulkan on an NVIDIA card. In 40 of them at most 0.02 % of the pixels are off by more than 8 of 255. The other is `msaa8`, which is the same as the picture without that setting: this GPU seems to have no 8 samples.
- With SPIR-V alone, four tests of `packages/runner` that open a GPU failed there.

## Decision

1. **The engine's own shaders are committed with SPIR-V and MSL,** and so are those of `examples/`. `bun tools/build_shaders.ts` writes both without `--formats`. A checkout and a release work on a Mac without another step.
2. **A game whose `sausage.toml` does not say `[shaders] formats` gets both,** on every system (`cook.usual_formats`). `formats = ["spirv"]` still means Vulkan alone, and such a game is told so on a Mac, as before.
3. **`sausage build` and `sausage run` ship only what their system can use** (`ship_formats`), when the manifest does not say `formats`:

   | Built on | Its shaders have |
   | --- | --- |
   | Linux | SPIR-V |
   | Windows | SPIR-V, and DXIL if the engine's shaders were made with it |
   | macOS | SPIR-V and MSL, as Vulkan is still tried first |

   This holds for the game's shaders in its packs (`PackPlan.keep_formats`) and for the engine's in the program. The files in `.sausage/assets` keep all they have.
4. **A manifest that says `formats` ships just those,** on every system.
5. **An optional pack keeps all codes,** with its patches, so that one file of it is right for every system. In a program of one file (`--single-file`) nothing is delivered on its own, and all of it is trimmed. Mods bring no shaders (ADR 0089).
6. **Shaders do not count for `sim_digest`.** They are treated as `cosmetic_only` names are (`assets.is_cosmetic`). Otherwise a player on a Mac and one on Windows, whose shaders now differ, could not play together. A shader only draws, and no mod can bring one.
7. **DXIL stays on request.** It takes DXC, which most machines do not have, and has not run on Direct3D 12.

The engine's shaders are code (`packages/render/src/shaders_gen.blood`). While the program is compiled, the copy of that file which is staged for the game has only the codes that ship, and then the usual one is put back, as with `own_build.blood` (ADR 0089).

Nothing changes in the files' format, in which driver is chosen, or in what `sausage cook --shader` does without `--formats`. This is in Ring 1 (`packages/assets`, `packages/cook`, `packages/cli`) and in the data of `packages/render`, and all of it is Core. A game's shaders are cooked again once, as the cooker's index notices the new formats.

## Alternatives considered

- **Add MSL only when `sausage` runs on a Mac:** smaller files elsewhere, but what a game's shaders are cooked to, and whether Metal's language can say them, would depend on the machine.
- **Ship both everywhere:** one pack for all systems, but each player on Windows and Linux gets code that nothing there can run.
- **Trim optional packs too:** smaller, but a store would need one for each system.
- **Make the engine's MSL only when a release for macOS is packed:** the repository stays smaller, but whoever works from a checkout on a Mac has to know of a script first, and tests there would not see what ships.
- **A metallib instead of source:** starts faster, but only Apple's compiler makes one (ADR 0069).

## Limits & risks

- **Size:** `shaders_gen.blood` grows from 2.5 to 4.9 MB of source, and the shaders of the examples from 0.4 to 1.0 MB. Cooking takes no longer (0.83 s for all of the engine's, against 0.85 s, in ADR 0069). A release for Windows or Linux does not grow.
- **The packs of two systems differ,** where they have shaders of the game. `build_id` then differs too, and a program for one system refuses the packs of the other. `sausage build` never made a program for another system than its own, so each has its packs already.
- **`formats = ["spirv"]` on a Mac** leaves Metal out of the engine's shaders as well, so such a release needs a Vulkan driver there.
- **Pre-mortem — a shader that is fine on Vulkan stops a cook on Linux,** because Metal's language cannot say it, such as `arrayLength` on a storage buffer. *Mitigation:* the cooker names the shader, and to leave `msl` out of the formats is the way on. All shaders in this repository translate.
- **Pre-mortem — MSL that Metal refuses is found late,** as nothing on Linux compiles it. *Mitigation:* `.github/workflows/macos.yml` draws with the committed shaders. A game's own are only seen on a Mac.
- **Not shown:** a window on Metal, a GPU that is not virtual, speed, and Macs with an Intel processor, for which Blood has no compiler. macOS is not a supported platform by this ADR.

## As built

- **Vulkan is as it was:** the SPIR-V of all 67 of the engine's shaders is the same to the byte, and so are the 41 pictures, before and after, on Linux.
- **What ships:** Ragball, built on Linux, has no MSL. Its program and both of its packs are the same to the byte as those of a build whose shaders were never given any. With `formats = ["spirv", "msl"]` the program is 0.6 MB larger (22.0 against 21.4 MB), and its packs 0.4 MB (15.4 against 14.9 MB).
- **Found while it was built:** decision 6. A test builds the same game with and without MSL, and compares the digests.
- **Not shown:** a release that was built on Windows or on a Mac, only what `ship_formats` says for them.
