# ADR 0118: Asynchronous render target readback

- **Date:** 2026-12-31
- **Status:** Proposed
- **Builds on:** [ADR 0007](0007-gpu-and-render-as-built.md), [ADR 0074](0074-core-and-optional-modules.md), [ADR 0114](0114-web-stack.md)

## Open questions

1. Should the first release capture the swapchain or arbitrary float formats? **Recommend single-sample RGBA8 textures and targets only.** A scene target already supports a portable screenshot path.
2. Should pending requests survive gameplay code replacement? **Recommend cancellation on successful swap.** It costs an occasional retry and prevents orphaned staging allocations.

## Context

A game wants to save a thumbnail while the next frame continues. [Gpu.read_texture](../../packages/platform/src/services.blood) waits and copies into a borrowed slice. [SDL](../../packages/sdl3/csrc/gpu.c) waits on a fence. [bgpu's native path](../../packages/gpu_bgpu/src/resources.blood) reads a buffer synchronously and [its Wasm path](../../packages/gpu_bgpu/src/live.blood) reports `gpu.cannot_wait`. [Runner checks](../../packages/runner_core/src/contract.blood) also use synchronous screen reads. Keep that contract intact.

[Godot's RenderingDevice](https://docs.godotengine.org/en/stable/classes/class_renderingdevice.html#class-renderingdevice-method-texture-get-data-async) delivers request-time pixels by callback and warns about bandwidth. Adopt the snapshot semantics. Polling avoids calling code in an unloaded guest. [WebGPU mapping](https://developer.mozilla.org/en-US/docs/Web/API/GPUBuffer/mapAsync) completes by promise. The [vendored bridge](../../third_party/bgpu/pkg/bgpu-hal/web/bgpu.js) starts a pending read but throws on synchronous buffer reads. Starting a map alone cannot deliver a capture.

A [developer trying asynchronous texture reads](https://forum.godotengine.org/t/compute-shader-renderingdevice-texturegetdataasync-dont-seems-to-work/110485) reported trouble getting a result. A single report cannot establish reliability. Expose the age and state of each request so a pending read can be distinguished from a failed one.

## Decision

- **Ring.** Ring 1 owns `platform.Gpu`, `platform.Render`, validation and image composition with zero FFI. Ring 2 owns device memory, browser imports and host storage. Ring 0 rules never depend on readiness or pixels.
- **Module tier.** Core `platform` and `gpu` expose the contract and probe. Optional `render`, `sdl3`, `gpu_bgpu` and `web_host` supply selected functionality. Only Dev builds link runner and guest bridges.
- **Reload tier.** [Tiers 0 and 1](../ARCHITECTURE.md) can replace the source or shader after submission. The snapshot survives. On committed Tier 2 or 3 handoff, cancel the old guest's tickets before unloading it. A failed swap leaves them live. Restart for ABI changes.

### Ownership and ordering

Expose the following service operations. Each handle contains a session identity, slot and generation. Never reuse a live identity. Retire a slot on generation exhaustion. The device owns staging memory. No request retains a caller slice.

| Operation | Contract |
| --- | --- |
| `Gpu.begin_read_texture(texture)` | Return a `ReadTicket` with extent, format and checked packed size, or a diagnostic. Immediately submit a level-zero copy after earlier writes and before later writes on the same queue. |
| `Gpu.poll_read(ticket, mut out)` | Return Pending without writing, Ready with exact byte count, or Failed with a diagnostic. An empty output can query readiness. If ready but short, return NeedBytes(size) without consuming. |
| `Gpu.cancel_read(ticket)` | Invalidate immediately. Retire resources when safe even if nobody polls again. Repeated cancellation is harmless. |
| `Render.request_capture(target)` | Validate a live render target, begin its read after a successful `render_to`, and return a distinct `CaptureId` or a diagnostic. |
| `Render.poll_capture(id)` | Poll with empty output. On NeedBytes allocate once and collect into an owned `Capture` with width, height, format and pixels. Propagate Pending or Failed. |
| `Render.cancel_capture(id)` | Release the capture slot and cancel the underlying read. |

Ready and terminal failure consume the ticket. Later polls report stale, including IDs restored from saved game state. Pin the original allocation through copy completion even if released, replaced or resized. Reject screen, transient, depth, compressed, multisampled, uninitialized and incompatible sources before admission. Accept `.Rgba8` and [target format](../../packages/render/src/resources.blood) `.Rgba8Srgb`. Preserve stored bytes and alpha exactly, top row first, RGBA order, four bytes per pixel with no row padding. Carry the format through export.

Limit each device to four slots and 64 MiB of padded staging space in total, including cancelled work still retiring. Check row, alignment, height and host-size products before allocation. Return busy on temporary exhaustion or too-large for an impossible request. Pump retirements during frame processing and polling. Shutdown drains or abandons resources through device teardown. Device loss fails outstanding reads. Report code, path, expected, actual, did_you_mean and fix in `core.Diagnostic`.

### Providers

- **SDL_GPU.** Submit a download into a transfer buffer with a fence. Query the fence before mapping. Copy whole rows, unmap and release. Never call the synchronous wait path from a poll.
- **Native bgpu.** Use copy-source textures, a map-readable staging buffer and [asynchronous mapping](../../third_party/bgpu/pkg/bgpu/buffer.blood) with nonblocking progress on Vulkan, Metal and D3D12. Use a 256-byte aligned staging pitch and strip padding.
- **WebGPU/Wasm.** Extend the pinned bridge and record the patch in the [manifest](../../third_party/manifest.toml). Store promise state by device epoch and request generation. Return to the event loop. On a later poll, copy the mapped range into the current Wasm memory view in one batch and unmap. Handle rejection, cancellation, memory growth and late resolution after device replacement. Never retain a Wasm pointer in JavaScript or spin awaiting progress.

Update all layers, including the [probe](../../packages/gpu/src/probe.blood), [guest table](../../packages/guest/src/table.blood) and runner GPU operations. Version both sides together. Transfer status and one caller-owned byte span across the ABI. No vector or callback crosses it. Show counts, bytes, age in frames, failures and cancellations in text/JSON and the GPU probe without exposing pixels.

### Saving a capture

After Ready, convert linear color to display encoding if needed and handle alpha according to the producer. Build a Blood `image.Image` and call `image.png_encode` as in [the cooker](../../packages/cook/src/jpeg.blood). Handle encoding failure. Write the PNG to a dedicated [SaveStore](../../packages/platform/src/storage.blood) slot with `write_slot_atomic`. Check admission and `poll_status` before reporting success, including [browser storage](../../packages/web_host/src/storage.blood). Serialize writes so status belongs to the intended save.

[Host](../../packages/platform/src/host.blood) only offers facts today. A game needing external export can provide a separate optional host service for a user-selected file or browser download. Keep paths, permission prompts and user gestures outside Render. A denied export leaves the saved slot intact.

## Rollout

| Slice | Scope / files | Needs | Acceptance proof | State |
| --- | --- | --- | --- | --- |
| 1 | `packages/platform`, `packages/gpu`, service layers | — | Script Pending, short output, Ready, stale and failed polls. Prove no partial writes, checked sizes and zero heap allocations on pending polls. | planned |
| 2 | `packages/sdl3`, `packages/gpu_bgpu` | 1 | On Vulkan, Metal and D3D12 capture a 65×3 corner pattern, overwrite and release it, then verify original bytes. Trace zero waits and run SDL ASan. | planned |
| 3 | `third_party/bgpu`, `packages/gpu_bgpu`, `compat/checks.toml` | 1 | In Chrome and Firefox or Safari prove frame progress while pending, exact odd rows after memory growth, rejection and cancellation during device loss. | planned |
| 4 | `packages/render`, `packages/guest`, `packages/runner_core`, `packages/web_host` | 2, 3 | Swap guests during capture, reject stale IDs, recover all capacity and round-trip PNG through memory and browser slots. Verify failed swaps retain tickets. | planned |

## Alternatives considered

- Waiting at the next frame moves the stall and can prevent the browser from settling the promise.
- A linear ticket improves local ownership checks but cannot reclaim forgotten work when an entire guest disappears.

## Limits & risks

- **Small case.** A one-pixel row can return padding instead of the next pixel. Test distinct rows at widths 1, 63, 64 and 65.
- **Large case and pre-mortem.** Repeated 4K captures can consume the budget before the first promise settles. Count retiring allocations and reject excess work. Mapping asynchronously still leaves a large CPU copy and PNG encoding cost. Schedule encoding outside the hot draw path. Measure before promising a capture rate.

## As built
