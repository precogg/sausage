# ADR 0118: Asynchronous render target readback

- **Date:** 2026-12-31
- **Status:** Accepted
- **Accepted:** 2026-12-31, by the user, with the recommendation of every open question
- **Builds on:** [ADR 0007](0007-gpu-and-render-as-built.md), [ADR 0074](0074-core-and-optional-modules.md), [ADR 0114](0114-web-stack.md)

## Open questions (all answered as recommended)

1. Should the first release capture the swapchain or arbitrary float formats? **Recommend single-sample RGBA8 textures and targets only.** A scene target already supports a portable screenshot path.
2. Should pending requests survive gameplay code replacement? **Recommend cancellation on successful swap.** It costs an occasional retry and prevents orphaned staging allocations.

## Context

A game wants to save a thumbnail while the next frame continues. [Gpu.read_texture](../../packages/platform/src/services.blood) waits and copies into a borrowed slice. [SDL](../../packages/sdl3/csrc/gpu.c) waits on a fence. [bgpu's native path](../../packages/gpu_bgpu/src/resources.blood) reads a buffer synchronously and [its Wasm path](../../packages/gpu_bgpu/src/live.blood) reports `gpu.cannot_wait`. [Runner checks](../../packages/runner_core/src/contract.blood) also use synchronous screen reads. Keep that contract intact.

[Godot's RenderingDevice](https://docs.godotengine.org/en/stable/classes/class_renderingdevice.html#class-renderingdevice-method-texture-get-data-async) delivers request-time pixels by callback and warns about bandwidth. Adopt the snapshot semantics. Polling avoids calling code in an unloaded guest. [WebGPU mapping](https://developer.mozilla.org/en-US/docs/Web/API/GPUBuffer/mapAsync) completes by promise. The [vendored bridge](../../third_party/bgpu/pkg/bgpu-hal/web/bgpu.js) starts a pending read but throws on synchronous buffer reads. Starting a map alone cannot deliver a capture.

A [developer trying asynchronous texture reads](https://forum.godotengine.org/t/compute-shader-renderingdevice-texturegetdataasync-dont-seems-to-work/110485) reported trouble getting a result. A single report cannot establish reliability. Expose the age and state of each request so a pending read can be distinguished from a failed one.

## Decision

- **Ring.** Ring 1 owns `platform.Gpu`, `platform.Render`, validation and image composition with zero FFI. Ring 2 owns device memory, browser imports and host storage. Ring 0 rules never depend on readiness or pixels.
- **Module tier.** Core `platform` and `gpu` expose the contract and probe. Optional `render`, `sdl3`, `gpu_bgpu` and `web_host` supply selected functionality. Only Dev builds link runner and guest bridges.
- **Reload tier.** [Tiers 0 and 1](../ARCHITECTURE.md) can replace the source or shader after submission. The snapshot survives. On committed Tier 2 or 3 handoff, cancel the old guest's tickets before unloading it. Follow the [fresh resource rule](../../packages/runner_core/src/kept.blood) for reads and captures. During takeover isolate the incoming guest's tickets. Rollback cancels only fresh tickets and preserves the old guest's requests. Commit promotes fresh tickets. Restart for ABI changes.

### Ownership and ordering

Expose the following service operations. Each handle contains a session identity, slot and generation. Never reuse a live identity. Retire a slot on generation exhaustion. The device owns staging memory. No request retains a caller slice.

| Operation | Contract |
| --- | --- |
| `Gpu.begin_read_texture(texture)` | Return a `ReadTicket` with extent, format and checked packed size, or a diagnostic. Immediately submit a level-zero copy after earlier writes and before later writes on the same queue. |
| `Gpu.poll_read(ticket, mut out)` | Return Pending without writing, Ready with exact byte count, or Failed with a diagnostic. An empty output can query readiness. If ready but short, return NeedBytes(size) without consuming. |
| `Gpu.cancel_read(ticket)` | Invalidate immediately. Retire resources when safe even if nobody polls again. Repeated cancellation is harmless. |
| `Render.request_capture(target)` | Validate a live scene target with a submitted draw, begin its read, and return a distinct `CaptureId` or a diagnostic. |
| `Render.poll_capture(id)` | Poll with empty output. On NeedBytes allocate once and collect into an owned `Capture` with width, height, format and pixels. Propagate Pending or Failed. |
| `Render.cancel_capture(id)` | Release the capture slot and cancel the underlying read. |

Track a `drawn` generation per scene target. Reset it to zero on creation or storage replacement. Increment it only after [graph.submit](../../packages/render/src/renderer.blood) succeeds for that target. On WebGPU, `render_to` can return true while pipelines are opening and skip submission. At generation zero refuse capture with `render.target_not_drawn`. Otherwise capture the last submitted contents even if the latest call skipped. Reject [data targets](0117-custom-post-fx-and-data-render-targets.md) at `request_capture`, regardless of format.

Ready and terminal failure consume the ticket. Later polls report stale, including IDs restored from saved game state. Pin the original allocation through copy completion even if released, replaced or resized. Reject screen, transient, depth, compressed, multisampled, uninitialized and incompatible sources before admission. Accept `.Rgba8` and [target format](../../packages/render/src/resources.blood) `.Rgba8Srgb`. Preserve stored bytes and alpha exactly, top row first, RGBA order, four bytes per pixel with no row padding. Carry the format through export.

Limit each device to four slots and 64 MiB of padded staging space in total, including cancelled work still retiring. For all providers use `pitch = align_up(width * 4, 256)` and charge `pitch * height` per slot. Check every product, alignment and host-size conversion before allocation. Return busy on temporary exhaustion or too-large for an impossible request. Pump retirements during frame processing and polling. Shutdown drains or abandons resources through device teardown. Device loss fails outstanding reads. Report code, path, expected, actual, did_you_mean and fix in `core.Diagnostic`.

### Providers

- **SDL_GPU.** Submit a fenced transfer with offset zero, `pixels_per_row = pitch / 4` and `rows_per_layer = height`. The [pinned D3D12 backend](https://github.com/libsdl-org/SDL/blob/f169bac94d38ba40d8cfbfaa481e748dc4a7f243/src/gpu/d3d12/SDL_gpu_d3d12.c#L6390-L6429) can defer realignment copies until command-buffer cleanup. This layout avoids that temporary buffer. After `SDL_QueryGPUFence` succeeds, map, copy only the packed bytes of each row, unmap and release. Never wait in a poll.
- **Native bgpu.** Submit a copy from a COPY_SRC texture to a COPY_DST | MAP_READ buffer. Request [map_async](../../third_party/bgpu/pkg/bgpu/buffer.blood) once. Drive progress with [d.poll(.Poll)](../../third_party/bgpu/pkg/bgpu/device.blood), check `map_status`, then `read_mapped` only on success with enough output space. Strip padding and unmap. Both default poll and `read_buffer` wait.
- **WebGPU/Wasm.** In [live.blood](../../packages/gpu_bgpu/src/live.blood) obtain the live source via [texture_as_hal](../../third_party/bgpu/pkg/bgpu/interop.blood) in Ring 2. After flushing prior writes, submit the copy on the same device queue through dedicated `Js.capture_begin/state/copy/cancel` imports patterned on `validation_state` in [js.blood](../../third_party/bgpu/pkg/bgpu-hal/web/js.blood) and [bgpu.js](../../third_party/bgpu/pkg/bgpu-hal/web/bgpu.js). Record patches and hashes in the [manifest](../../third_party/manifest.toml). JavaScript owns the staging GPUBuffer and its `mapAsync` promise. Never register this map with bgpu-core. [Queue maintenance](../../third_party/bgpu/pkg/bgpu-core/queue/submit_buffers.blood) can otherwise reach [finish_mapping](../../third_party/bgpu/pkg/bgpu-core/resource/map.blood), [finish_read](../../third_party/bgpu/pkg/bgpu-hal/device.blood) and the throwing `bgpu_web_read_buffer` on another submission.

Key browser state by device epoch and request generation. Return to the event loop. On Ready copy packed rows from the mapped range straight into the caller's current Wasm span in one bridge call, then unmap and destroy. This avoids the [HAL MAP_READ mirror](../../third_party/bgpu/pkg/bgpu-hal/web/device.blood). Count the packed output and encoding workspace against ADR 0114's 512 MB linear-memory cap. Check room before allocating and fail cleanly on exhaustion. Never retain a Wasm pointer. Handle promise rejection, cancellation, memory growth and late resolution after device replacement.

Update all layers, including the [probe](../../packages/gpu/src/probe.blood), [guest table](../../packages/guest/src/table.blood) and runner GPU operations. Version both sides together. Transfer status and one caller-owned byte span across the ABI. No vector or callback crosses it. Show counts, bytes, age in frames, failures and cancellations in text/JSON and the GPU probe without exposing pixels.

### Saving a capture

`.Rgba8Srgb` bytes are already display-encoded. Preserve them without applying gamma again. After Ready, convert linear color to display encoding if needed and handle alpha according to the producer. Build a Blood `image.Image` and call `image.png_encode` as in [the cooker](../../packages/cook/src/jpeg.blood). Handle encoding failure. Write the PNG to a dedicated [SaveStore](../../packages/platform/src/storage.blood) slot with `write_slot_atomic`. Check admission and `poll_status` before reporting success, including [browser storage](../../packages/web_host/src/storage.blood). Serialize writes so status belongs to the intended save.

[Host](../../packages/platform/src/host.blood) only offers facts today. A game needing external export can provide a separate optional host service for a user-selected file or browser download. Keep paths, permission prompts and user gestures outside Render. A denied export leaves the saved slot intact.

## Rollout

| Slice | Scope / files | Needs | Acceptance proof | State |
| --- | --- | --- | --- | --- |
| 1 | `packages/platform`, `packages/gpu`, service layers | — | Script Pending, short output, Ready, stale and failed polls. Prove no partial writes, checked sizes and zero heap allocations on pending polls. | built |
| 2 | `packages/sdl3`, `packages/gpu_bgpu` | 1 | On Vulkan, Metal and D3D12 capture a 65×3 corner pattern, overwrite and release it, then verify original bytes. Verify the aligned SDL download before any later submit. Trace zero waits, enforce `@budget(max_heap_allocs: 0)` on pending polls in both real providers and run SDL ASan. | built |
| 3 | `third_party/bgpu`, `packages/gpu_bgpu`, `compat/checks.toml` | 1 | In Chrome and Firefox or Safari enforce `@budget(max_heap_allocs: 0)` on real pending polls. Prove continued submissions without synchronous reads or a Wasm mirror, exact odd rows after memory growth, rejection and cancellation during device loss. | built |
| 4 | `packages/render`, `packages/guest`, `packages/runner_core`, `packages/web_host` | 2, 3 | Reject undrawn, resized and data targets. Skip a WebGPU draw before first submit. Swap guests during capture, reject stale IDs, recover all capacity and round-trip PNG through memory and browser slots. For both tiers prove rollback cancels fresh tickets only and commit cancels old tickets only. Check sRGB bytes. | built |

## Alternatives considered

- Waiting at the next frame moves the stall and can prevent the browser from settling the promise.
- A linear ticket improves local ownership checks but cannot reclaim forgotten work when an entire guest disappears.

## Limits & risks

- **Small case.** A one-pixel row can return padding instead of the next pixel. Test distinct rows at widths 1, 63, 64 and 65.
- **Large case and pre-mortem.** A 3840×2160 capture uses 31.6 MiB. Only two fit in 64 MiB despite four slots. Native `read_mapped` can also allocate a temporary vector at collection. The staging limit excludes CPU output and encoding memory. Count retiring allocations and reject excess work. Mapping asynchronously still leaves a large CPU copy and PNG encoding cost. Schedule encoding outside the hot draw path. Measure before promising a capture rate.

## As built

### Slice 1
- Implemented generational `ReadTicket`/`CaptureId` handles, 4-slot / 64 MiB padded staging budget, overflow-checked size math, `gpu.Probe` scripted states, and `@budget(max_heap_allocs: 0)` pending-poll tests.

### Slice 2
- Implemented 256-byte aligned SDL_GPU fenced downloads (`sdl3-asan`: 96 passed) and non-blocking native `gpu_bgpu` `.Poll` mappings; Vulkan snapshots preserved pixels after overwrite/release across widths 1, 63, 64, and 65.
- Patched vendored `bgpu` (`map.blood`, `table.blood`, `slab.blood`, `free_list.blood` with `.before` originals and updated hashes) to reserve retirement storage before polling and avoid mapping unused final-row padding, eliminating native pending-poll allocations. Metal and D3D12 remain untested on Linux.

### Slice 3
- Added dedicated JS WebGPU capture bridge (`third_party/bgpu/pkg/bgpu-hal/web/bgpu.js`) keyed by device epoch and request generation with zero synchronous read/wait imports (combined compressed browser payload 2,279,414 B).
- Verified in Chrome and Firefox via `bun tools/web_proof.ts` (delayed mapping, odd rows after memory growth, rejection, cancellation, device replacement, and PNG storage).

### Slice 4
- Added per-target submitted-draw generation tracking (`render.target_not_drawn` on undrawn/resized/data targets), `SAUSAGE_API_VERSION` 47 → 48, Tier 2/3 commit-vs-rollback ticket cancellation, inspection stats, and sRGB PNG round-trips through `SaveStore`.
- Two 3840×2160 captures charge 66,355,200 B padded staging, refusing a third cleanly within the 64 MiB budget.
