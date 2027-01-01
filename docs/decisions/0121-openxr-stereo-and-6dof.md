# ADR 0121: VR Through OpenXR: One Pass for Both Eyes, Foveation, and Tracked Hands (`packages/openxr`)

- **Date:** 2026-12-31
- **Status:** Proposed
- **Builds on:** [ADR 0045](0045-render-look-post-processing-and-quality.md), [ADR 0084](0084-headless-replay.md), [ADR 0114](0114-web-stack.md), [ADR 0117](0117-custom-post-fx-and-data-render-targets.md)
- **Requires:** [ADR 0120](0120-android-target.md) slices 1 and 2, for slices 6 and 7

## Open questions

1. **What does a frame on Quest give up?** Foveation does not reach passes after the scene, and each of those costs a trip through memory. Should Quest get a short path that draws the scene and its tone curve in one pass, without bloom, occlusion, depth of field or `post_fx`? *(Recommended: yes. PC VR keeps the full path. A game whose look is a `post_fx`, such as an underwater volume, puts that into its surface shaders for Quest.)*
2. **Where do tracked poses live?** In `InputFrame`, so that takes, loops and replays have them, or in a service of their own? *(Recommended: in `InputFrame`. It raises `SAUSAGE_API_VERSION` and makes each recorded tick about 300 bytes larger.)*
3. **Is fixed foveation on by default?** Meta is [looking into a GPU crash on Quest 3](https://developers.meta.com/horizon/feedback/vr/investigations/1044460291548939/) with native Vulkan apps that use the runtime's density map, and names no way around it. *(Recommended: off until slice 7 has run for an hour on a headset with the OS of that day; then `Medium`.)*

## Context

*A Closer Look: Sea Life* asks for stereo at 72 to 90 Hz on Quest 3 and for PC VR, with a camera held in two hands, a wrist computer and panels in the world.

### What the code has

- **Multiview is there in bgpu**, from `@builtin(view_index)` in WGSL to the Vulkan render pass. `platform.PassDesc`, `PipelineDesc` and `gpu_bgpu` do not pass it on, and their textures have one layer.
- **OpenXR's way in is there too:** [interop.blood](../../third_party/bgpu/pkg/bgpu-hal/vulkan/interop.blood) takes an instance, a device and images that others made, which is what `XR_KHR_vulkan_enable2` and its swapchains need.
- **Foveation is not.** bgpu has the Vulkan structs for `VK_EXT_fragment_density_map` and nothing that uses them. The pass, its key and its framebuffer are in one file, [render_pass.blood](../../third_party/bgpu/pkg/bgpu-hal/vulkan/render_pass.blood).
- **SDL_GPU has no multiview**, so this is for `gpu_bgpu` only.
- **Five fields of the frame differ between eyes:** `view_proj`, `eye`, `ahead`, `right` and `up` in [frame.part.saus.wgsl](../../shaders/frame.part.saus.wgsl). Sun, fog, lamps, cascades and `game` are the same.
- `platform.Camera` has one symmetric `fov_deg`. A headset's eyes are not symmetric.

### What was tried

A probe drew two triangles into a texture of two layers with one draw call, moved and colored by `view_index`, and read both layers back:

| Device | 1 sample | 4 samples |
| --- | --- | --- |
| RTX 3070, driver 580.178.04, `MULTIVIEW` | Right in all 7 runs | Refused by bgpu: layered multisampling needs `MULTISAMPLE_ARRAY` |
| The same, with `MULTISAMPLE_ARRAY` | **GPU fault** (Xid 13, "Shader Program Header 9 Error"), and the program hangs. 4 of 4 runs | Not reached |
| Lavapipe, with both | Right | Right |

On lavapipe the Khronos validation layer, with synchronization checks, found nothing. On desktop Vulkan that feature changes nothing that bgpu asks the driver for, as far as the code shows, so **the cause is not known**. Slice 1 has to find it.

### What others do

- Meta's guides call for [one array swapchain, multiview and a density map](https://developers.meta.com/horizon/documentation/native/android/os-fixed-foveated-rendering/) through `XR_FB_foveation` and its relatives. They report 6.5 to 21 % in one test, by level, and warn that later passes are not foveated.
- A separate tone mapping pass is [what most Quest games leave out](https://developers.meta.com/vr/blog/graphics-showcase-using-vulkan-subpasses-in-ue4-for-performant-tone-mapping-on-quest/). [Unity 6.3](https://discussions.unity.com/t/performant-and-energy-efficient-rendering-with-render-graph-and-on-tile-post-processing-for-untethered-xr-in-unity-6-3/1703007) keeps the whole frame in one native pass.
- Interfaces stay sharp on [compositor layers](https://developers.meta.com/horizon/documentation/native/android/os-fixed-foveated-rendering/), which foveation does not touch.
- **Thin evidence:** the layout and layer count of Meta's density map were not in the pages we read, and nothing here was measured on a headset.

## Decision

### `packages/openxr`

Ring 2, Optional, in the steady host. It owns the instance, session, spaces, swapchains and actions, and uses the Khronos loader, a **new native dependency** in `tools/build_deps.ts`, pinned by hash. On Android that is the loader of 1.0.34 or later, as [Meta requires](https://developers.meta.com/horizon/documentation/native/android/mobile-openxr).

OpenXR picks the Vulkan device, so the session makes it first and `gpu_bgpu.Session.adopt` takes it. Images of the swapchain become ids in `gpu_bgpu`'s table, and `SCREEN` is the image of this frame.

A frame: wait, begin, run the ticks that are due, **ask for the eyes again as late as possible**, draw, end. Game time stays on the fixed step. `shouldRender` false still ends the frame, without layers.

### What a game sees

```blood
// platform, Ring 1
pub struct Pose { pub pos: core.V3, pub rot: core.Quat }
pub struct XrHand {
    pub tracked: u32, pub grip: Pose, pub aim: Pose
    pub velocity: core.V3, pub spin: core.V3
    pub trigger: f32, pub squeeze: f32, pub stick_x: f32, pub stick_y: f32
    pub buttons: u32, pub touches: u32
}
pub struct XrInput { pub active: u32, pub recentered: u32, pub head: Pose, pub hands: [XrHand; 2] }

pub service Xr {
    fn state() -> XrState                 // session, refresh rate, boundary, whether the game has focus
    fn eyes(rig: Pose) -> StereoCamera    // late, for drawing only
    fn pulse(hand: u32, strength: f32, seconds: f32)
    fn set_foveation(level: Foveation)
    fn set_panels(panels: [XrPanel])      // textures of `render_to`, shown as compositor layers
}
```

- **Poses for play are in `InputFrame.xr`,** in metres from the play space's floor, sampled for each tick, and so are on tapes. **`Xr.eyes` is for drawing and is not:** it is newer than the tick's head pose, as `WindowState` is from outside. A rule that reads it would not replay, so it is not reachable from `sim/`.
- `rig` puts the play space into the world. Moving and snap turning are the game's.
- A lost hand keeps its last pose with `tracked: 0`. No `NaN` leaves the host.
- The pads of `SeatInput` are also filled: sticks, triggers, A, B, X and Y. Menus work before a game knows about VR.
- Bindings are suggested for Touch controllers and the simple controller. Hand tracking and eye tracking are not part of this.
- `XrProbe` gives scripted poses in tests, and `StaticXr` is a desktop without a headset.

### Stereo in `render`

`Render.render_stereo(StereoCamera, …)` beside `render_frame`. `StereoCamera` has, for each eye, a pose and the four angles of its view.

- **One submission, one pass, two layers.** Shadow maps, lamps and culling are done once, culling against a volume that holds both eyes.
- **Shaders get a second variant when cooked.** In it, `frame.view_proj` and the other four fields read from an array by `view_index`. A game's surfaces and vertex shaders need no change. Full-screen shaders read `texture_2d_array`. Only targets that set `[xr] stereo = true` cook these, as they double the code.
- **Full path (PC):** the passes there are now, with two layers each.
- **Short path (Quest):** shadow maps, then one pass with 4 samples that ends in the swapchain's image. Tone curve, gain and fog are in the surface shader. No depth prepass. What it cannot do is refused when the quality is set, with a `core.Diagnostic` that names the feature, not dropped in silence.

### Foveation

`PassDesc` gets `density: TextureId`. A patch in `third_party/bgpu` adds the attachment to the pass, its key, the pipelines made for it, and the framebuffer. Levels are `Off`, `Low`, `Medium`, `High`. Where the extension is missing, as on most PCs, `Xr.state` says so and the level stays `Off`. Subsampled images and `VK_QCOM` extensions wait for measurements.

### Seeing what happens

`sausage dev --target quest` runs against the PC's OpenXR runtime. Without one, `SAUSAGE_XR=sim` gives two eyes and hands on the mouse and keys, in the window. `openxr.Session.describe` gives poses, missed frames and the time of each step as text and JSON, and the debug overlay draws hands, aim rays and the boundary.

## Rollout

| Slice | Scope / files | Needs | Acceptance proof | State |
| --- | --- | --- | --- | --- |
| 1 | Layers and view masks in `platform.Gpu`, `gpu.Graph`, `gpu_bgpu` | — | The probe above as a test, with 1 and 4 samples, on lavapipe **and NVIDIA**. The cause of the GPU fault is known | planned |
| 2 | `Pose`, `XrInput`, `Xr`, `XrProbe`, takes with poses, `SAUSAGE_XR=sim` | — | A take with moving hands replays to the same state. Takes of before still load. No allocation in a tick | planned |
| 3 | Stereo shader variants, `render_stereo`, full path | 1 | Each layer matches `render_frame` from that eye within 2/255. CPU time of a frame is at most 1.15 times that of one eye | planned |
| 4 | `packages/openxr` on the desktop | 1, 2, 3 | `hello_xr`'s steps against Monado with simulated devices, without errors from validation; then a PC headset | planned |
| 5 | Short path | 3 | `sandbox_xr` in one scene pass. Each refused feature has a test | planned |
| 6 | OpenXR on Quest: loader, manifest, lifecycle | 4, 5, ADR 0120 slices 1 and 2 | 72 Hz for 10 minutes on Quest 3, fewer than 1 in 1000 frames late; taking the headset off and on works | planned |
| 7 | Foveation and its bgpu patch | 6 | GPU time at each level on Quest 3. One hour at `High` without a crash, or the default stays `Off` | planned |
| 8 | Panels as compositor layers, pointing at a `ui.View` with `aim` | 4 | A button on a wrist panel is pressed by ray, in a test with `XrProbe` and on a headset | planned |

Slices 1, 2 and ADR 0120's slice 1 depend on nothing and can start together.

## Alternatives considered

- **Two passes, one for each eye:** works with `Viewport` today and needs only an offset projection. It doubles draw calls on a mobile CPU. It stays as the reference that slice 3 is compared with.
- **WebXR:** the browser build exists, but WebGPU in WebXR is not something we can rely on across headsets, and multiview and foveation are out of our hands there.
- **Meta's own SDK:** ties PC VR and other headsets to another path. All that is needed has an OpenXR extension.
- **Poses in a service only:** a smaller `InputFrame`, but every take of a VR game would be wrong in silence.
- **Copying the whole frame uniform for each eye:** simpler to cook. It is over 2 KB, mostly lamps, for five fields that differ.

## Limits & risks

- **Pre-mortem: the game's look does not fit on Quest.** The short path leaves out what made it. *Mitigation:* slice 5 runs on the desktop, so that it is judged by eye before there is a headset build.
- **Pre-mortem: everything works in the simulator and makes people ill on a head.** Late eyes, wrong prediction or a wrong projection do that. *Mitigation:* slice 4 ends on a real headset, and `describe` shows the age of the pose that was drawn.
- **The bgpu patch** has to be carried through each update of bgpu. It should be offered upstream.
- **Screen-space effects** (occlusion, sharpening, outlines) can differ between eyes, which is tiring. Each is looked at in slice 3 and is off in VR until then.
- Meta's performance numbers are its own, and for other engines.
