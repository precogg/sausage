# ADR 0108: Present Vulkan frames from a private screen texture

- **Date:** 2026-12-26
- **Status:** Accepted
- **Accepted:** 2026-12-26, by the user
- **Built:** yes
- **Builds on:** [ADR 0007](0007-gpu-and-render-as-built.md), [ADR 0029](0029-window-and-cursor.md)

## Answered on 2026-12-26

1. Should every Vulkan window pay for one texture and one transfer per frame? Yes. The failure is visible only on the display and there is no reliable way to detect an affected driver or compositor.

## Context

On COSMIC Linux with an RTX 3070 and driver 580.178.04, a camera caught stripes drawn underneath opaque UI. The completed GPU frames always showed the opaque bar. Waiting for the queue to go idle and switching from XWayland to Wayland both failed to prevent flashes. Rendering privately and copying once stopped them. The experiment does not isolate which component exposed unfinished work.

[The renderer](../../packages/render/src/renderer.blood) can append masks, overlays and more UI after the scene. A copy inside the scene pass would leave those draws exposed. A renderer-only change would also miss callers that submit their own graphs.

## Decision

Follow the [delayed acquisition strategy](https://indxzero.github.io/ue544cvarwiki/articles/r.vulkan.delayacquirebackbuffer/index.html) in the [SDL GPU backend](../../packages/sdl3/csrc/gpu.c). This is Ring 2, Core Spine, in the persistent host. Rebuild the host to change it. Games keep the same batched interface and screen pipelines.

1. For Vulkan windows, begin the frame at the window's pixel size. Hidden, minimized and zero-sized windows have no ready screen. Reuse a single device-owned color target in the screen pipeline format. Disable cycling and let SDL order reads and writes on the GPU timeline. On resize, allocate first and release the old handle through SDL, which defers destruction while commands still use it.
2. Record every pass into its usual target. Only the meaning of the screen handle changes. After the last pass, use [SDL's paced acquisition](https://wiki.libsdl.org/SDL3/SDL_WaitAndAcquireGPUSwapchainTexture) on that same command buffer. The existing wait moves to submission. There is no extra CPU fence, queue drain or second submission. Recording is complete at acquisition, GPU execution can still be pending.
3. Copy matching extents and formats verbatim. If the surface changed size or switched between RGBA and BGRA, blit the full image with nearest sampling. Never sample, cycle, retain or release the swapchain image. Submit even when acquisition yields no image so other recorded work survives. Report acquisition failures through submit and rebuild a broken swapchain before the next frame.
4. Preserve direct presentation on Metal and D3D12. Headless screens and explicit render targets keep their existing readback paths. The private image is internal and grants no new capture access.

## Alternatives considered

- Acquiring early and copying would shorten the time spent writing the image, but still reserve it during graph construction.
- Submitting private work separately could overlap GPU execution with acquisition. It adds a queue submission and complicates pacing and cleanup. Revisit if profiling shows a bottleneck.

## Limits & risks

- A 32-bit 1280×720 target costs 3.52 MiB. At 3840×2160 the target costs 31.64 MiB and a read plus write at 60 Hz amounts to 3.98 GB/s before compression. Rapid resizing can temporarily retain old allocations.
- A surface may disappear after a ready screen was returned. [The fault harness](../../packages/sdl3/tests/lost_windows.c) observes the actual acquisition result. It checks two passes on the same texture before acquisition, a single transfer, a resize between sizing and acquisition, loss and recovery.
- A software screenshot cannot establish display correctness. For a physical check, draw a high-contrast pattern under an opaque bar, confirm a positive control on the original backend, then repeat with the same camera position, scene and pixel mask. Verify the covered pixels in completed frames too.

## As built

On XWayland at 1280×720, the four magenta stripes appeared together in 10 of 329 camera frames on the original build and 0 of 330 on the new one. Counted from present 4 through the last present. The three GPU sample values matched across all 1,302 original and 1,298 new samples. Ordinary menu frames recorded 389 draws before acquisition and one full-screen copy afterwards.

After 60 warmup frames, the paced runs averaged 119.6 and 119.1 presents/s respectively. In a separate run, GPU timestamps bracketing the copy gave 16.5 µs median and 120.8 µs at the 95th percentile over 1,232 samples. These timings include synchronization at the timestamp stages and exclude surrounding layout transitions. They do not predict the cost on other hardware.

On native Wayland the same mask detected stripes in 2 of 632 camera frames before and 0 of 633 after. Mean throughput was 57.9 and 58.1 presents/s. The 95th percentile interval rose from 24.5 to 31.4 ms in those short runs. Another new run measured 27.0 ms. This does not establish equal tail latency.

The optional window test passed on Xvfb with Xfwm. On COSMIC both builds failed the same assertions. XWayland kept a requested 320-wide window at 640. Native Wayland passed resizing and mode changes but lacked the window icon protocol.
