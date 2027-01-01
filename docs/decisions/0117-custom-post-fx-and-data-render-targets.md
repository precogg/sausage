# ADR 0117: Custom post effects and data render targets

- **Date:** 2026-12-31
- **Status:** Accepted
- **Accepted:** 2026-12-31, by the user, with the recommendation of every open question
- **Builds on:** [ADR 0035](0035-wgsl-shaders.md), [ADR 0045](0045-render-look-post-processing-and-quality.md), [ADR 0074](0074-core-and-optional-modules.md), [ADR 0114](0114-web-stack.md)

## Open questions (all answered as recommended)

1. Should each pane have one custom effect or an ordered list? **Recommend one.** It bounds scratch space and gives every effect the same unmodified scene inputs.

## Context

A depth contour needs the scene before tone mapping. A procedural field needs repeated draws into signed channels without a camera. Both need the same fullscreen triangle, shader validation and resource lifetime rules.

[Render](../../packages/platform/src/services.blood) offers scene targets and UI effects. [Target creation](../../packages/render/src/resources.blood) fixes the format at `.Rgba8Srgb`. [PixelFormat](../../packages/platform/src/gpu.blood) includes `.R8`, `.Rg8` and `.Rgba16Float` but lacks a pair of signed half floats. [Cook](../../packages/cook/src/shader.blood) distinguishes four shader uses by included parts.

[Scene rendering](../../packages/render/src/renderer.blood) can draw separate flat depth, resolve multisampled color and call [draw_post](../../packages/render/src/pass_post.blood). Its fast path presents directly. The longer path starts with depth of field. [HDR pipelines](../../packages/render/src/pipelines.blood) use `.Rgba16Float`.

[Godot's depth example](https://docs.godotengine.org/en/stable/tutorials/shaders/advanced_postprocessing.html) uses a camera-facing mesh to access viewport depth. We adopt viewport-local depth access and let the engine draw the triangle. [Unity's Blit guidance](https://docs.unity3d.com/ScriptReference/Graphics.Blit.html) warns about reading the destination. We reject that alias before submission. Neither example establishes how many effects a game needs.

A [Godot developer reported depth artifacts with MSAA](https://forum.godotengine.org/t/reading-from-depth-texture-produces-noticeable-artifacts-with-msaa-enabled/71544). That motivates the silhouette test below. It does not predict the size of the error with a separate depth pass.

## Decision

- **Ring.** Ring 1 owns the services, cooker, graph and renderer with zero FFI. Ring 2 translates formats and submits batches. Ring 0 never reads GPU results.
- **Module tier.** Core owns `platform`, `assets` and `gpu`. Optional `render` works with either Optional GPU provider. Cook and guest bridges stay Dev.
- **Reload tier.** Under the [reload ladder](../ARCHITECTURE.md), Tier 1 builds replacement pipelines for every live format before swapping any. Failure keeps the previous generation. Follow [Kept](../../packages/runner_core/src/kept.blood) for both Tier 2 and Tier 3. Reuse matching shaders, but give the incoming build fresh zeroed data targets. Recreate and reseed them before use even after exact-layout restore. Never draw into the outgoing build's targets during takeover. On commit invalidate old targets and on rollback release fresh ones and restore the old frame. Restart the host for ABI changes.

### Two interfaces for one draw

Add mutually exclusive `#include "post_fx"` and `#include "data_fx"` to asset shaders. Add a `use` field, game texture count and parameter byte length to an `SGS4` shader header. Read SGS1–3 as before. Check the header against reflected bindings at cook and load and preserve it when stripping formats. Mirror scope entries in typed asset keys and [scope TOML](../../packages/assets/src/scope_toml.blood).

Expose `Render.add_post_fx` and `Render.add_data_fx` with distinct typed IDs and matching reload and release calls. Both use the [fullscreen vertex shader](../../shaders/fullscreen.vert.saus.wgsl), one fragment output (`vec4f`), no blending, depth writes or discard. Cache pipelines by shader generation, use and destination format. Validate texture count, sampler compatibility, finite parameters and device limits before recording. Pack parameters as consecutive `vec4f` words in fragment uniform slot 1. Require exactly the cooked byte length, including zero for an empty block. Reject short or extra data before either provider can pad it.

Add both uses to [prepare_pipeline](../../packages/render/src/prepare.blood), including the target format for data. On WebGPU poll across frames because [settle_draws](../../packages/gpu/src/device.blood) can fail with `gpu.cannot_wait`. Follow the pending [EffectChange](../../packages/render/src/pass_ui.blood) pattern on Tier 1 reload. Keep drawing with the old generation until all replacements validate. Without a good generation, follow the [stand-in policy](../../packages/render/src/pipelines.blood). A missing or broken post shader passes the scene through with a visible debug mark. A missing or broken data shader returns Failed without writing. Report both faults.

| Use | Fragment uniform slot 0 | Sampled slots in order | Destination |
| --- | --- | --- | --- |
| `post_fx` | Pane [Frame](../../shaders/frame.part.saus.wgsl) in scene pixels | Linear HDR `scene_color`, single-sample `scene_depth`, then game textures | Separate HDR scratch image |
| `data_fx` | Target dimensions and reciprocals | Game textures from slot 0, possibly none | Persistent data target, level zero |

### Pane order

Use a separate batched `Render.set_frame_post_fx` like `set_frame_lights`. Copy at most one record per pane into frame storage and clear it each frame. Each fixed C record holds pane index, shader ID, counts, up to four texture IDs and sixteen `vec4f` words. Reject duplicates and overflow. Apply the same binding limits to data draws. Keep [PostProcess](../../packages/platform/src/look.blood) and its raw ABI array unchanged. [Look interpolation](../../packages/look/src/lerp.blood) and `.look.toml` cover built-ins only. Game code supplies custom parameters each frame.

Any active invocation makes both `wants_post` and `post_reads_depth` true, so `needs_flat_depth` requests real depth even with all built-ins off. Insert one graph pass in `pass_post.blood` after scene resolve and before `draw_dof`. Start with a copy of the entire resolved image. Draw each enabled nonempty pane in viewport order, clipped to its rectangle. All draws sample the original. Replace `hdr` itself with the result before computing DOF and `lit`. This also covers the ungraded pane that presents `hdr` directly when grade is last. Continue with shafts, bloom, grading, tone mapping and UI. Without an effect allocate no scratch image.

Derive local UVs from `pane_uv(position.xy)` in the fragment stage. Fullscreen vertex UVs span the shared image. Follow [pane](../../shaders/pane.part.saus.wgsl) and [DOF](../../shaders/dof.part.saus.wgsl). Declare `scene_depth: texture_depth_2d` with no depth sampler. Only `textureLoad` at level zero may read it. Reject sampling this slot at cook time. Provide helpers that clamp taps to texel centers inside the pane before mapping to the shared image. Use level zero for scene color and nearest loads for reverse depth (zero means background). Preserve scene alpha. Raw texture reads can cross pane boundaries. These helpers protect ordinary filters and provide no isolation against deliberately written shaders.

### Persistent data

`Render.add_data_target(w, h, format, mipmaps)` returns a sampled, single-sample `TextureId`. Accept linear `.R8`, `.Rg8`, `.Rg16Float` and `.Rgba16Float`. Append the new enum value without renumbering the [SDL table](../../packages/sdl3/csrc/gpu.c) and update [bgpu mapping](../../packages/gpu_bgpu/src/resources.blood). `Rg16Float` needs no optional feature in the [bgpu format table](../../third_party/bgpu/pkg/bgpu-types/format/support.blood). Still check size arithmetic, renderability, sampling and requested mip support at creation. Clear all levels to zero. Release through the target owner. Reject scene draws to data targets.

`Render.render_shader_to(target, shader, textures, params)` returns `Drawn | Pending | Failed`. Use a separate reusable [Graph](../../packages/gpu/src/graph.blood) on the same device. Each submit advances its own age and probe history. Submit a full overwrite in call order only once pipelines are ready. Pending leaves the destination untouched. Retry next frame. Skip scene, post and UI entirely. Keep leading channels, with normalized formats clamping to 0–1. Generate the full requested mip chain after each write before any subsequent sample. Reject stale IDs and any source sharing destination storage, including another mip. Alternate A → B then B → A, swapping roles only on Drawn, after successful submission including mip work. Retain referenced resources until submission retires.

In [gpu_bgpu](../../packages/gpu_bgpu/src/mip.blood), cache the mip module and sampler per device, pipeline per format on that device, and level views and bind groups per texture. Release with their owners and invalidate on device loss.

Report failures through `core.Diagnostic` with code, path, expected, actual, did_you_mean and fix. Expose pane, generation, format, extent and mip count in text/JSON and label passes in the [probe](../../packages/gpu/src/probe.blood). Keep draw storage reusable and pass bindings batched across the [guest ABI](../../packages/guest/csrc/sausage_api.h).

## Rollout

| Slice | Scope / files | Needs | Acceptance proof | State |
| --- | --- | --- | --- | --- |
| 1 | `packages/platform`, `packages/gpu`, `packages/sdl3`, `packages/gpu_bgpu` including mip caches | — | Check old format numbers, signed RG round trip via a display shader, unsupported mips and overflow on both providers. Budget warmed `gpu_bgpu` mip generation at `@budget(max_heap_allocs: 0)` and count resource creations. Run SDL ASan. | built |
| 2 | Shader parts, assets, render preparation and pending reload. Update [device.blood](../../packages/gpu/src/device.blood) `shader_desc`, `shader_codes`, `shader_discards`, cook `keep_codes` and [build_shaders.ts](../../tools/build_shaders.ts) | 1 | Cook both uses for WGSL, SPIR-V, MSL and DXIL. Round-trip SGS1–4 through stripping. Reject mixed parts, sampled depth and wrong parameter lengths. Exercise both stand-ins, Pending and a late refusal retaining the old variant. | built |
| 3 | `packages/render/src/pass_post.blood`, `renderer.blood`, frame service and ABI | 2 | Probe order at 1× and 4× MSAA with DOF on and off. Test effect only, tonemap Off, no FXAA. Check invocation limits, frame reset, adjacent panes, untouched UI and the disabled fast path. | built |
| 4 | `packages/render/src/resources.blood`, guest and runner tables, `compat/checks.toml`. Add Kept kinds `PostFx`, `DataFx`, `DataTarget` (texture owner), `Due.PostFx`, `Due.DataFx` and existing `Due.Release` for targets. Extend [assets.blood](../../packages/runner_core/src/assets.blood) `shows` and `show` with `reload_post_fx` and `reload_data_fx` cases | 2, 3 | Run 100 alternating draws on odd extents between scene frames on desktop and WebGPU. Verify unchanged scene HDR, depth and MSAA pool IDs, age and probe graph. Test Tier 2/3 reseeding and rollback. Sample the last mip, reject feedback before submit and budget warmed draw recording at zero heap allocations. | built |

## Alternatives considered

- A general game-owned render graph would expose transient resource lifetimes and backend scheduling for two fixed draw shapes.
- A single shader signature would require dummy depth and camera bindings on every data draw.

## Limits & risks

- **Small case.** One thin edge at 4× MSAA blends several color samples against one depth sample. A contour can flicker. Document the mismatch and test a moving silhouette. No per-sample reconstruction is promised.
- **Large case and pre-mortem.** Two 4096² RGBA half-float targets cost 256 MiB before mips. Another HDR image can exhaust a device. Report bytes before allocation, reject unsupported requests and let the caller reduce resolution. GPU simulation remains presentation-only. Reseeding interrupts it on reload. A separate graph protects the scene pool but each data submission still costs queue time.

## As built

### Slice 1
- Added `.Rg16Float` with format-support and size guards across `platform`, `gpu`, `sdl3` (ASan verified), and `gpu_bgpu`.
- Cached mip shader module, sampler, per-format pipelines, and per-texture views/bind groups in `gpu_bgpu/src/mip.blood` (`@budget(max_heap_allocs: 0)` on warmed pass).

### Slice 2
- Upgraded cooked shader header to `SGS4` for `post_fx` and `data_fx` (`SGS1`–`SGS3` remain readable), verified across WGSL, SPIR-V, MSL, and real DXC 1.10 DXIL (`SAUSAGE_REQUIRE_DXC=1`).
- Wired `post_effects`/`data_effects` in scopes, stand-in shaders, and pending reload with late-refusal retention.

### Slice 3
- Added `set_frame_post_fx` (up to 16 draws, one per pane), running in one pass after MSAA resolve and before DOF; verified on GPU at 1× and 4× MSAA, DOF on/off, ungraded/no-FXAA, sub-pixel moving silhouettes, odd-width adjacent panes, untouched UI, and zero extra pass/texture when disabled.

### Slice 4
- `render_shader_to` runs on its own graph: 100 alternating 37×23 draws leave scene HDR/depth/MSAA pool IDs, ages, and probe graph unchanged at zero heap allocations (~37 µs SDL, ~100 µs bgpu on RTX 3070 with mips).
- `SAUSAGE_API_VERSION` raised 46 → 47; added `Session.fx()`, `Session.describe_data()`, `platform.data_target_bytes`, and `Graph.pool_text`; takeover draws to old targets fail with `memory.old_target`.
- Verified in Chrome and Firefox via `bun tools/web_proof.ts` (2,048,334 B gzipped wasm+JS, under 3 MB cap). DXIL signed but D3D12/Metal runtime untested.
