# ADR 0117: Custom post effects and data render targets

- **Date:** 2026-12-31
- **Status:** Proposed
- **Builds on:** [ADR 0035](0035-wgsl-shaders.md), [ADR 0045](0045-render-look-post-processing-and-quality.md), [ADR 0074](0074-core-and-optional-modules.md), [ADR 0114](0114-web-stack.md)

## Open questions

1. Should each pane have one custom effect or an ordered list? **Recommend one.** It bounds scratch space and gives every effect the same unmodified scene inputs.
2. Should devices silently widen two-channel float targets? **Recommend explicit failure.** Games can request four channels when the extra memory fits.

## Context

A depth contour needs the scene before tone mapping. A procedural field needs repeated draws into signed channels without a camera. Both need the same fullscreen triangle, shader validation and resource lifetime rules.

[Render](../../packages/platform/src/services.blood) offers scene targets and UI effects. [Target creation](../../packages/render/src/resources.blood) fixes the format at `.Rgba8Srgb`. [PixelFormat](../../packages/platform/src/gpu.blood) includes `.R8`, `.Rg8` and `.Rgba16Float` but lacks a pair of signed half floats. [Cook](../../packages/cook/src/shader.blood) distinguishes four shader uses by included parts.

[Scene rendering](../../packages/render/src/renderer.blood) can draw separate flat depth, resolve multisampled color and call [draw_post](../../packages/render/src/pass_post.blood). Its fast path presents directly. The longer path starts with depth of field. [HDR pipelines](../../packages/render/src/pipelines.blood) use `.Rgba16Float`.

[Godot's depth example](https://docs.godotengine.org/en/stable/tutorials/shaders/advanced_postprocessing.html) uses a camera-facing mesh to access viewport depth. We adopt viewport-local depth access and let the engine draw the triangle. [Unity's Blit guidance](https://docs.unity3d.com/ScriptReference/Graphics.Blit.html) warns about reading the destination. We reject that alias before submission. Neither example establishes how many effects a game needs.

A [Godot developer reported depth artifacts with MSAA](https://forum.godotengine.org/t/reading-from-depth-texture-produces-noticeable-artifacts-with-msaa-enabled/71544). That motivates the silhouette test below. It does not predict the size of the error with a separate depth pass.

## Decision

- **Ring.** Ring 1 owns the services, cooker, graph and renderer with zero FFI. Ring 2 translates formats and submits batches. Ring 0 never reads GPU results.
- **Module tier.** Core owns `platform`, `assets` and `gpu`. Optional `render` works with either Optional GPU provider. Cook and guest bridges stay Dev.
- **Reload tier.** Under the [reload ladder](../ARCHITECTURE.md), Tier 1 builds replacement pipelines for every live format before swapping any. Failure keeps the previous generation. Tier 2 preserves host resources. At Tier 3 rebind surviving handles and release unclaimed ones. Restart the host for ABI changes.

### Two interfaces for one draw

Add mutually exclusive `#include "post_fx"` and `#include "data_fx"` to asset shaders. Store the use, texture count and parameter layout in a versioned wrapper around the existing shader payload for these uses only. Keep old payloads readable. Check the wrapper against reflected bindings at cook and load. Preserve it when stripping formats. Mirror scope entries in typed asset keys and [scope TOML](../../packages/assets/src/scope_toml.blood).

Expose `Render.add_post_fx` and `Render.add_data_fx` with distinct typed IDs and matching reload and release calls. Both use the [fullscreen vertex shader](../../shaders/fullscreen.vert.saus.wgsl), one fragment output (`vec4f`), no blending, depth writes or discard. Cache pipelines by shader generation, use and destination format. Validate texture count, sampler compatibility, finite parameters and device limits before recording. Pack parameters as consecutive `vec4f` words in fragment uniform slot 1. An empty block needs no caller data.

| Use | Fragment uniform slot 0 | Sampled slots in order | Destination |
| --- | --- | --- | --- |
| `post_fx` | Pane [Frame](../../shaders/frame.part.saus.wgsl) in scene pixels | Linear HDR `scene_color`, single-sample `scene_depth`, then game textures | Separate HDR scratch image |
| `data_fx` | Target dimensions and reciprocals | Game textures from slot 0, possibly none | Persistent data target, level zero |

### Pane order

Add an optional effect invocation to each pane's post settings. Any active invocation makes both `wants_post` and `post_reads_depth` true, so `needs_flat_depth` requests real depth even with all built-ins off. Insert one graph pass in `pass_post.blood` after scene resolve and before `draw_dof`. Start with a copy of the entire resolved image. Draw each enabled nonempty pane in viewport order, clipped to its rectangle. All draws sample the original. Feed the result to both the DOF input and its no-blur fallback, then shafts, bloom, grading, tone mapping and UI. Without an effect allocate no scratch image.

Expose pane-local UVs and helpers that clamp taps to texel centers inside the pane before mapping to the shared image. Use level zero for scene color and nearest loads for reverse depth (zero means background). Preserve scene alpha. Raw texture reads can cross pane boundaries. These helpers protect ordinary filters and provide no isolation against deliberately written shaders.

### Persistent data

`Render.add_data_target(w, h, format, mipmaps)` returns a sampled, single-sample `TextureId`. Accept linear `.R8`, `.Rg8`, `.Rg16Float` and `.Rgba16Float`. Append the new enum value without renumbering the [SDL table](../../packages/sdl3/csrc/gpu.c) and update [bgpu mapping](../../packages/gpu_bgpu/src/resources.blood). Check size arithmetic, renderability, sampling and requested mip support at creation. Clear all levels to zero. Release through the target owner. Reject scene draws to data targets.

`Render.render_shader_to(target, shader, textures, params)` records a full overwrite through the [GPU graph](../../packages/gpu/src/graph.blood) and submits in call order. Skip scene, post and UI entirely. Keep leading channels, with normalized formats clamping to 0–1. Generate the full requested mip chain after each write before any subsequent sample. Reject stale IDs and any source sharing destination storage, including another mip. Alternate A → B then B → A, swapping roles only after success. Retain referenced resources until submission retires.

Report failures through `core.Diagnostic` with code, path, expected, actual, did_you_mean and fix. Expose pane, generation, format, extent and mip count in text/JSON and label passes in the [probe](../../packages/gpu/src/probe.blood). Keep draw storage reusable and pass bindings batched across the [guest ABI](../../packages/guest/csrc/sausage_api.h).

## Rollout

| Slice | Scope / files | Needs | Acceptance proof | State |
| --- | --- | --- | --- | --- |
| 1 | `packages/platform`, `packages/gpu`, `packages/sdl3`, `packages/gpu_bgpu` | — | Check old format numbers, signed RG round trip via a display shader, unsupported mips and overflow on both providers. Run SDL ASan. | planned |
| 2 | `shaders/`, `packages/cook`, `packages/assets`, `packages/render` | 1 | Cook both uses for WGSL, SPIR-V, MSL and DXIL. Reject mixed parts and wrong layouts. Reload a bad variant and draw the old one. | planned |
| 3 | `packages/render/src/pass_post.blood`, `renderer.blood` | 2 | Probe order at 1× and 4× MSAA with DOF on and off. Compare adjacent panes, untouched UI and the disabled fast path. | planned |
| 4 | `packages/render/src/resources.blood`, guest and runner tables, `compat/checks.toml` | 2, 3 | Run 100 alternating draws on odd extents on desktop and WebGPU. Sample the last mip, reject feedback before submit and budget warmed draw recording at zero heap allocations. | planned |

## Alternatives considered

- A general game-owned render graph would expose transient resource lifetimes and backend scheduling for two fixed draw shapes.
- A single shader signature would require dummy depth and camera bindings on every data draw.

## Limits & risks

- **Small case.** One thin edge at 4× MSAA blends several color samples against one depth sample. A contour can flicker. Document the mismatch and test a moving silhouette. No per-sample reconstruction is promised.
- **Large case and pre-mortem.** Two 4096² RGBA half-float targets cost 256 MiB before mips. Another HDR image can exhaust a device. Report bytes before allocation, reject unsupported requests and let the caller reduce resolution. GPU simulation remains presentation-only.

## As built
