# ADR 0121: VR Through OpenXR: One Pass for Both Eyes, Foveation, and Tracked Hands (`packages/xr`, `packages/openxr`)

- **Date:** 2026-12-31
- **Status:** Proposed
- **Builds on:** [ADR 0045](0045-render-look-post-processing-and-quality.md), [ADR 0074](0074-core-and-optional-modules.md), [ADR 0084](0084-headless-replay.md), [ADR 0114](0114-web-stack.md), [ADR 0117](0117-custom-post-fx-and-data-render-targets.md)
- **Requires:** [ADR 0120](0120-android-target.md) slices 1 to 3, for slices 6 and 7

## Open questions

1. **How does a game keep a look like an underwater volume on Quest?** Work after the scene is not foveated, and costs a trip through memory. Such work can run in tile memory, but only if it reads just its own pixel, and neither bgpu nor its shader compiler can do that today. *(Recommended: allow `post_fx` on Quest, at full or half resolution, and measure it on a headset in slice 5. Build the way through tile memory (slice 9) only if the numbers ask for it.)*
2. **Where do tracked poses live?** In `InputFrame`, so that takes, loops and replays have them, or in a service of their own? *(Recommended: in `InputFrame`. It makes each tick in memory 256 bytes larger, and raises both ABI numbers.)*
3. **Is fixed foveation on by default?** Meta is [looking into a GPU crash on Quest 3](https://developers.meta.com/horizon/feedback/vr/investigations/1044460291548939/) with native Vulkan apps that use the runtime's density map, and names no way around it. *(Recommended: off until slice 7 has run for an hour on a headset with the OS of that day; then `Medium`.)*

## Context

*A Closer Look: Sea Life* asks for stereo at 72 to 90 Hz on Quest 3 and for PC VR: an underwater camera held in two hands, with a live picture on its back, a dive computer on the wrist, panels in the world, sound in space and a calm view.

### What the code has

- **Multiview is in bgpu**, from `@builtin(view_index)` in WGSL to the Vulkan render pass. `platform.PassDesc`, `PipelineDesc` and `gpu_bgpu` do not pass it on, their textures have one layer, and the [cook](../../packages/cook/src/shader.blood) and [layout.blood](../../packages/gpu_bgpu/src/layout.blood) check shaders without it.
- **bgpu breaks a rule of multiview.** [command_pass.blood](../../third_party/bgpu/pkg/bgpu-hal/vulkan/command_pass.blood) sets the viewport and scissor *before* the render pass begins. With multiview, [such state is undefined once a subpass starts](https://docs.vulkan.org/spec/latest/chapters/renderpass.html#renderpass-multiview).
- **OpenXR's way in is there:** [interop.blood](../../third_party/bgpu/pkg/bgpu-hal/vulkan/interop.blood) takes an instance, a device and images that others made.
- **Foveation is not.** bgpu has the structs of `VK_EXT_fragment_density_map` and nothing that uses them.
- **SDL_GPU has no multiview**, so this is for `gpu_bgpu` only.
- **A view is taken to be symmetric.** `ray_through` in [frame.part.saus.wgsl](../../shaders/frame.part.saus.wgsl) goes from `ahead`, and the eyes of a headset look past the middle of their picture. [Shadows](../../shaders/shadow.part.saus.wgsl) need `ahead` as the unit vector that it is. [pass_lens.blood](../../packages/render/src/pass_lens.blood) and [pass_vfx.blood](../../packages/render/src/pass_vfx.blood) have camera data of their own.
- **A tape is written field by field.** [tape.blood](../../packages/runner_core/src/tape.blood) joins ticks whose pads and keys are equal, so a pose that is only added to `InputFrame` would be lost in silence.
- **The game's effect reads its neighbours.** Its ocean shader (`assets/shaders/ocean_post.saus.wgsl` in the game) draws the sky, the sea, shafts of light and the waterline on the dome port, where no mesh is, and also refracts and scatters the scene, for which it reads other pixels and their depth.

### What was tried

A probe drew two triangles into a texture of two layers with one draw call, moved and colored by `view_index`, and read both layers back:

| Device | 1 sample | 4 samples |
| --- | --- | --- |
| RTX 3070, driver 580.178.04, `MULTIVIEW` | Right in all 7 runs | Refused by bgpu: layered multisampling needs `MULTISAMPLE_ARRAY` |
| The same, with `MULTISAMPLE_ARRAY` | **GPU fault** (Xid 13, "Shader Program Header 9 Error"), and the program hangs. 4 of 4 runs | Not reached |
| Lavapipe, with both | Right | Right |
| Lavapipe, with both, and the viewport set inside of the pass | Right in 3 runs | Right in 3 runs |

The validation layer, with synchronization checks, found nothing on lavapipe, also with the wrong order. The undefined viewport may be why the GPU faulted, but the feature that set it off changes nothing that bgpu asks a desktop driver for, so **the cause is not proven**. The corrected probe has not run on NVIDIA yet.

### What others do

- Meta's guides call for [one array swapchain, multiview and a density map](https://developers.meta.com/horizon/documentation/native/android/os-fixed-foveated-rendering/) through `XR_FB_foveation` and its relatives. They report 6.5 to 21 % in one test, by level, and warn that later passes are not foveated.
- **Tone mapping in tile memory.** Meta showed [a second subpass in UE4](https://developers.meta.com/vr/blog/graphics-showcase-using-vulkan-subpasses-in-ue4-for-performant-tone-mapping-on-quest/) at 0.6 to 1 ms, in 2021, and says that most Quest games did without tone mapping as another pass costs too much. [Unity 6.3](https://discussions.unity.com/t/performant-and-energy-efficient-rendering-with-render-graph-and-on-tile-post-processing-for-untethered-xr-in-unity-6-3/1703007) does grading, tone mapping and vignette that way, with foveation. Both say that bloom, blur and depth of field cannot, as they read neighbours.
- Interfaces stay sharp on [compositor layers](https://developers.meta.com/horizon/documentation/native/android/os-fixed-foveated-rendering/), which foveation does not touch.
- **Thin evidence:** the pages of the extension that we could read ([1](https://registry.khronos.org/OpenXR/specs/1.1/man/html/XR_FB_foveation_vulkan.html), [2](https://registry.khronos.org/OpenXR/specs/1.1/man/html/XrSwapchainImageFoveationVulkanFB.html)) do not say the layout, format or layer count of the density map. Nothing here was measured on a headset.

## Decision

| What | Ring | Module tier | Reload |
| --- | --- | --- | --- |
| `packages/xr`: services, types, probe, simulator | 1 | Optional (the simulator: Dev) | With the game's code |
| `packages/openxr` | 2 | Optional | Stays in the host; a change restarts it |
| `Pose` and `XrInput` in `platform`; stereo in `gpu`, `gpu_bgpu`, `render` | 1, 2 for `gpu_bgpu` | As they are | Shaders and pipelines as [ADR 0045](0045-render-look-post-processing-and-quality.md) and 0117 |

[ADR 0074](0074-core-and-optional-modules.md)'s Rule A puts an optional module's services into its own package, and its table beside the game's (`SausageExt`). Only what `InputFrame` and `Render` carry is in `platform`.

### What a game sees

```blood
// platform. All are @repr(C), with the derives that InputFrame's other parts have.
pub struct Pose { pub pos: core.V3, pub rot: core.Quat }
pub struct XrHand {
    pub flags: u32        // grip, aim, velocity: each valid or not, and followed or guessed
    pub grip: Pose, pub aim: Pose, pub velocity: core.V3, pub spin: core.V3
    pub trigger: f32, pub squeeze: f32, pub stick_x: f32, pub stick_y: f32
}
pub struct XrInput { pub flags: u32, pub buttons: u32, pub touches: u32, pub head: Pose, pub hands: [XrHand; 2] }
pub struct StereoCamera { pub eyes: [EyeView; 2], pub near: f32, pub far: f32 }  // a pose and four angles for each eye

// xr
pub service Xr {
    fn state() -> XrState                          // session, focus, refresh rates, boundary, foveation that the device can do
    fn pulse(hand: Hand, strength: f32, hz: f32, seconds: f32)
    fn set_refresh_rate(hz: f32) -> bool
    fn set_foveation(level: Foveation) -> bool
    fn set_panels(panels: [XrPanel])
}
pub service Eyes { fn now(rig: platform.Pose) -> platform.StereoCamera }
```

- **Poses for play are in `InputFrame.xr`,** in metres from the play space's floor, sampled for each tick. **`Eyes` is for drawing and newer than the tick.** A rule that read it would not replay, so it is a service of its own, which the generated glue provides to `draw` and not to `tick`.
- **A take keeps the poses.** They go into `ticks.bin` as they are, not into the JSON, and ticks that differ only in them are not joined. Takes of before load with no headset. `followed_by` keeps `recentered` until a tick has seen it, and `after_tick` clears it. A replay does not pulse. Netcode sends commands of the game, and does not change.
- **Nothing invalid leaves the host.** A pose that is not valid keeps the last one that was, and its flag says so. When the system's menu has the focus, buttons and triggers are 0. `NaN` is refused.
- `rig` puts the play space into the world. Moving, snap turning and a vignette for comfort are the game's; the vignette of `PostProcess` works in every path.
- The pads of `SeatInput` are also filled: sticks, triggers, A, B, X and Y. Menus work before a game knows about VR.
- **Sound:** `Pose.listener()` gives a `Listener` that turns with the whole head. `Camera.ears` stays level, and is for flat games.
- Bindings are suggested for Touch controllers and the simple controller. Hand tracking and eye tracking are not part of this.

**Panels are of two kinds.** One that belongs to the world, such as the wrist computer, is a mesh with a texture of `render_to`: fish and the camera hide it. One that must be sharp and may lie over everything, such as a pause menu, goes to `set_panels`: the compositor draws it, from a swapchain that `openxr` copies the texture into. `ui.ray_on_panel(ray, pose, size_m, view_w, view_h)` gives the place where `aim` meets either, for the `ui.View`'s pointer.

**The picture on the back of the camera** is `render_to_keep` with one `Camera` before `render_stereo`, as a photo is today. It has one layer and may have every effect.

### `packages/openxr`

It owns the instance, session, spaces, swapchains and actions, and uses the Khronos loader, a **new native dependency** in `tools/build_deps.ts`, pinned by hash and in the optional profile. For Android it is built from the loader's source, [1.0.34 or later](https://developers.meta.com/horizon/documentation/native/android/mobile-openxr), whose Android code, as far as we read it, calls [classes of the system only](https://raw.githubusercontent.com/KhronosGroup/OpenXR-SDK-Source/main/src/loader/android_utilities.cpp). ADR 0120's host gives it the `JavaVM` and the activity for `xrInitializeLoaderKHR`.

- **Device.** OpenXR says what it needs, makes the Vulkan instance and device together with what bgpu asks for, and `gpu_bgpu.Session.adopt` takes them, with one queue for both.
- **Images** of the swapchain are borrowed: `gpu_bgpu` neither presents nor destroys them, and gives each back in the layout that OpenXR wants, after the work on it was submitted. `SCREEN` is this frame's image.
- **A frame:** wait, begin, run the ticks that are due, ask for the eyes once, as late as possible, draw, end. The same eyes go to the renderer and to `xrEndFrame`. Each frame that began is ended, with no layers when `shouldRender` is false, drawing failed or tracking is lost. The desktop's own pacing and its habit of showing the last frame again are off.
- **The session's states lead, and not Android's.** `VISIBLE` without focus is `HostFacts.overlay_open`; `STOPPING` or `onPause`, in any order, is `suspended`. Events are still read then. No time has passed on resume. A lost session is made anew.
- **The manifest of an XR target** adds the loader's two permissions and `<queries>` for the runtime's broker ([source](https://raw.githubusercontent.com/KhronosGroup/OpenXR-SDK-Source/main/src/loader/AndroidManifest.xml.in)), the `IMMERSIVE_HMD` category, `android.hardware.vr.headtracking` and the list of Quest devices. Slice 6 checks the last two against Meta's page of that day.

### Stereo in `render`

`Render.render_stereo(eyes: StereoCamera, boxes, meshes, joints, debug_lines)`, beside `render_frame`. It counts as one pane for what `set_frame_*` gave. It takes no flat interface: `set_ui_draws` before it is refused with a diagnostic.

- **Rays.** `frame.right.w` and `frame.up.w`, which are 0 today, say how far the middle of the picture is from `ahead`. `ray_through` adds them. `ahead` stays a unit vector, and a flat picture stays the same to the bit. Every lens block, ribbons, decals and outlines are looked at for the same mistake.
- **One submission, one pass, two layers.** Shadow maps, lamps, levels of detail and the order of see-through things are chosen once, from the middle of both eyes, and culling uses a volume that holds both.
- **Shaders get a second variant when cooked.** In it the five fields that differ (`view_proj`, `eye`, `ahead`, `right`, `up`) are read by `view_index`, and the scene's color and depth are `texture_2d_array`; shadow maps and a game's own textures are not. Helpers such as `scene_at` hide this, and the cook refuses a raw `textureLoad` of the scene in a stereo target, with the helper to use instead. The variant is part of the cooked file's header, the cache key and reload. Only targets with `[xr] stereo = true` cook it.
- **Full path (PC):** the passes that there are now, with two layers each.
- **Quest path:** shadow maps, then one foveated scene pass in linear HDR with 2 or 4 samples, whose depth is not stored unless something reads it; then **one** last pass for exposure, grade, tone curve, vignette and the eye's color format. A `post_fx` goes between them, `at: .Full` or `.Half`; at half size it is put back with the help of depth. Occlusion, depth of field, bloom and a depth prepass are refused when asked for, in the quality **or** in a frame, with a `core.Diagnostic` that names the feature.

### Foveation

Each level is `Off`, `Low`, `Medium` or `High`. `PassDesc` gets `density: TextureId`, and bgpu a patch in more places than one: the public and core descriptors, its checks (the map is smaller than the pass and has one sample), barriers, the pass and its key, **the pass that pipelines are made against**, and framebuffers, whose lists of 17 attachments grow to 18. The feature is on only where the device has `fragmentDensityMap` and also `fragmentDensityMapNonSubsampledImages`, and the runtime gives a map whose layout and layers we know. Otherwise `Xr.state` says so and the level stays `Off`.

### Seeing what happens, and allocations

`SAUSAGE_XR=sim` under `sausage dev` gives two eyes, with the angles of a real headset, and hands on the mouse and keys. It is Dev and is not in a shipped app. `openxr.Session.describe` gives poses, states, missed frames and the time of each step as text and JSON, and the debug overlay draws hands, aim rays and the boundary. The pump of `openxr`, a tick with poses, and the recording of `render_stereo` have tests with `@budget(max_heap_allocs: 0)`.

## Rollout

| Slice | Scope / files | Needs | Acceptance proof | State |
| --- | --- | --- | --- | --- |
| 1 | bgpu sets viewport and scissor inside of the pass; layers and view masks in `platform.Gpu`, `gpu.Graph`, `gpu_bgpu` | — | A test of the order of commands. The probe as a test that **fails** on a wrong pixel, an error or a lost device, with 1, 2 and 4 samples, on lavapipe **and NVIDIA**. If NVIDIA still faults, the slice is not done | planned |
| 2 | `Pose`, `XrInput`, `packages/xr`, its probe, `ticks.bin`, both ABI numbers, scripted hands | — | Hands that move while all buttons rest replay from disk, in a new process without a window, to the same state. Takes of before load. An old game library is refused, and a game on SDL runs as before. `recentered` is seen by one tick | planned |
| 3 | Rays past the middle; `render_stereo`, shader variants, full path, the simulator's picture | 1, 2 | With strongly skewed eyes, known points in the world land where they should, and back. Each layer matches one eye drawn alone **with the same choices** within 2/255. Flat pictures do not change. The ocean game's own shaders cook. CPU time of a frame is at most 1.15 times that of one eye | planned |
| 4 | `packages/openxr` on the desktop | 1, 2, 3 | Against Monado with simulated devices: no validation errors; 0 and 3 ticks in a frame, lost tracking, lost focus, a failed draw and a new session. Then a PC headset | planned |
| 5 | Quest path, `post_fx` at half size | 3 | Each refused feature has a test. On a Quest 3, as soon as ADR 0120's slice 1 runs: GPU time of the last pass, and of an effect that costs as much as the ocean's, at full and half size. These numbers decide slice 9 | planned |
| 6 | OpenXR on Quest: loader, manifest, lifecycle, sound from the head | 4, 5, ADR 0120 slices 1 to 3 | 72 Hz for 10 minutes, fewer than 1 in 1000 frames late; the system's menu, and taking the headset off and on | planned |
| 7 | Foveation and its bgpu patch | 6 | A test scene shows fewer shaded pixels at the edge at each level, **by count, not by time alone**, with 4 samples, resolve and depth. One hour at `High` without a crash, or the default stays `Off` | planned |
| 8 | Panels of both kinds, `ray_on_panel` | 4 | A button on the wrist is pressed by ray, in a test and on a headset, and a hand in front hides it | planned |
| 9 | The last pass, and a `post_fx` that reads only its pixel, in tile memory | 5, 7 | Its own amendment, from slice 5's numbers | undecided |
| 10 | All of it in one scene: water, a live picture on a held camera, wrist computer, sound | 6, 8 | 72 Hz for 20 minutes on a Quest 3, with heat and late frames written down | planned |

Slices 1, 2 and ADR 0120's slice 1 depend on nothing and can start together.

## Alternatives considered

- **Two passes, one for each eye:** works with `Viewport` today and needs only the new rays. It doubles draw calls on a mobile CPU. It stays as the reference of slice 3.
- **Tone curve, fog and gain in the surface shaders on Quest,** as this ADR first said. See-through things would blend after the curve, the sky and lines need the same again, and the game's effect cannot be written that way at all.
- **Tile memory from the start:** the best result by Meta's and Unity's account. It needs subpasses in bgpu and input attachments in its shader compiler, and cannot hold the part of the ocean effect that reads neighbours. First the numbers.
- **WebXR:** WebGPU in WebXR is not something we can rely on across headsets, and multiview and foveation are out of our hands there.
- **Meta's own SDK:** ties PC VR and other headsets to another path. All that is needed has an OpenXR extension.
- **Poses in a service only:** a smaller `InputFrame`, but every take of a VR game would be wrong in silence.
- **`Xr` in `platform`:** every game would see it. It would break Rule A of ADR 0074.

## Limits & risks

- **Pre-mortem: the game's look does not fit on Quest.** The ocean effect is 1,266 lines and was made for a desktop. Half size may not be enough. *Mitigation:* slice 5 measures before the work on OpenXR for Quest, and the game may need a cheaper effect of its own there whatever we do.
- **Pre-mortem: everything works in the simulator and makes people ill on a head.** Late eyes, wrong prediction or a wrong projection do that. *Mitigation:* skewed eyes in slice 3, a real headset in slice 4, and `describe` shows the age of the pose that was drawn.
- **The bgpu patches** have to be carried through each update. They should be offered upstream, the order of viewport and pass first.
- **Screen-space effects** (occlusion, sharpening, outlines) can differ between eyes, which is tiring. They take the middle of the picture for `ahead` too. Each is looked at in slice 3 and is off in VR until then.
- Meta's performance numbers are its own, and for other engines.
