# ADR 0121: VR Through OpenXR: One Pass for Both Eyes, Foveation, and Tracked Hands (`packages/xr`, `packages/openxr`)

- **Date:** 2026-12-31
- **Status:** Accepted
- **Accepted:** 2026-12-31, by the user, with the recommendation of every open question
- **Builds on:** [ADR 0045](0045-render-look-post-processing-and-quality.md), [ADR 0074](0074-core-and-optional-modules.md), [ADR 0084](0084-headless-replay.md), [ADR 0114](0114-web-stack.md), [ADR 0117](0117-custom-post-fx-and-data-render-targets.md)
- **Requires:** [ADR 0120](0120-android-target.md) slices 1 and 2 for slice 5b, and slices 1 to 3 for slice 6 and those after it

## Open questions (all answered as recommended)

1. **How does a game keep a look like an underwater volume on Quest?** Work after the scene is not foveated, and costs a trip through memory. Such work can run in tile memory, but only if it reads just its own pixel, and neither bgpu nor its shader compiler can do that today. *(Recommended: allow `post_fx` on Quest, at full or half resolution, and measure it on a headset in slice 5b. Build the way through tile memory (slice 9) only if the numbers ask for it.)* **Answered on 2026-12-31:** allow `post_fx`, measure, then decide on slice 9.
2. **Where do tracked poses live?** In `InputFrame`, so that takes, loops and replays have them, or in a service of their own? *(Recommended: in `InputFrame`. It makes each tick in memory 256 bytes larger, and raises both ABI numbers.)* **Answered on 2026-12-31:** in `InputFrame`.
3. **Is fixed foveation on by default?** Meta is [looking into a GPU crash on Quest 3](https://developers.meta.com/horizon/feedback/vr/investigations/1044460291548939/) with native Vulkan apps that use the runtime's density map, and names no way around it. *(Recommended: off until slice 7 has run for an hour on a headset with the OS of that day; then `Medium`.)* **Answered on 2026-12-31:** off until slice 7 has run for an hour, then `Medium`.

## Context

*A Closer Look: Sea Life* asks for stereo at 72 to 90 Hz on Quest 3 and for PC VR: an underwater camera held in two hands, with a live picture on its back, a dive computer on the wrist, panels in the world, sound in space and a calm view.

### What the code has

- **Multiview is in bgpu**, from `@builtin(view_index)` in WGSL to the Vulkan render pass. `platform.PassDesc`, `PipelineDesc` and `gpu_bgpu` do not pass it on, their textures have one layer, and the [cook](../../packages/cook/src/shader.blood) and [layout.blood](../../packages/gpu_bgpu/src/layout.blood) check shaders without it.
- **bgpu breaks a rule of multiview.** [command_pass.blood](../../third_party/bgpu/pkg/bgpu-hal/vulkan/command_pass.blood) sets the viewport and scissor *before* the render pass begins. With multiview, [such state is undefined once a subpass starts](https://docs.vulkan.org/spec/latest/chapters/renderpass.html#renderpass-multiview).
- **OpenXR's way in is there:** [interop.blood](../../third_party/bgpu/pkg/bgpu-hal/vulkan/interop.blood) takes an instance, a device and images that others made.
- **Foveation is not.** bgpu has the structs of `VK_EXT_fragment_density_map` and nothing that uses them.
- **Smaller gaps:** [render_start.blood](../../third_party/bgpu/pkg/bgpu-core/command/render_start.blood) remembers only the first layer of a discarded attachment. [live.blood](../../packages/gpu_bgpu/src/live.blood) says that it can do 1 and 4 samples, so a request for 2 becomes 1 in silence. [device.blood](../../packages/gpu/src/device.blood) picks a shader's code by format alone, and refuses two of one format.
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
| The same, and the viewport set inside of the pass | **The same GPU fault**, 1 of 1 run | Not reached |
| Lavapipe, with both | Right | Right |
| Lavapipe, with both, and the viewport set inside of the pass | Right in 3 runs | Right in 3 runs |

The validation layer, with synchronization checks, found nothing on lavapipe, also with the wrong order. So the wrong order is a mistake to put right, and **not what makes the GPU fault**. The feature that sets it off changes nothing that bgpu asks a desktop driver for, as far as the code shows, so **the cause is not known**. The next step is to record the Vulkan calls and the SPIR-V with and without the feature on lavapipe, and to compare them.

### What others do

- Meta's guides call for [one array swapchain, multiview and a density map](https://developers.meta.com/horizon/documentation/native/android/os-fixed-foveated-rendering/) through `XR_FB_foveation` and its relatives. They report 6.5 to 21 % in one test, by level, and warn that later passes are not foveated.
- **Tone mapping in tile memory.** Meta showed [a second subpass in UE4](https://developers.meta.com/vr/blog/graphics-showcase-using-vulkan-subpasses-in-ue4-for-performant-tone-mapping-on-quest/) at 0.6 to 1 ms, in 2021, and says that most Quest games did without tone mapping as another pass costs too much. [Unity 6.3](https://discussions.unity.com/t/performant-and-energy-efficient-rendering-with-render-graph-and-on-tile-post-processing-for-untethered-xr-in-unity-6-3/1703007) does grading, tone mapping and vignette that way, with foveation. Both say that bloom, blur and depth of field cannot, as they read neighbours.
- Interfaces stay sharp on [compositor layers](https://developers.meta.com/horizon/documentation/native/android/os-fixed-foveated-rendering/), which foveation does not touch.
- **Thin evidence:** the pages of the extension that we could read ([1](https://registry.khronos.org/OpenXR/specs/1.1/man/html/XR_FB_foveation_vulkan.html), [2](https://registry.khronos.org/OpenXR/specs/1.1/man/html/XrSwapchainImageFoveationVulkanFB.html)) do not say the layout, format or layer count of the density map. Nothing here was measured on a headset.

## Decision

| What | Ring | Module tier | Reload |
| --- | --- | --- | --- |
| `packages/xr`: services, types, probe, and layers for a target without XR | 1 | Optional | With the game's code |
| `packages/xr_dev`: the simulator, and the table that carries the services over a reload, as `voice_dev` does | 2 | **Dev** | Stays in the host, so a session outlives a reload |
| `packages/openxr` | 2 | Optional | Stays in the host; a change restarts it |
| `Pose`, `XrInput` and `StereoCamera` in `platform`; stereo in `gpu`, `gpu_bgpu`, `render`, `cook`; `ui.ray_on_panel` | 1, 2 for `gpu_bgpu` | As they are | Shaders and pipelines without a restart, as in ADR 0045 and 0117; a changed layout needs a new host |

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

// xr. `tick` gets Pulse and nothing else; `draw` gets Show and nothing else.
pub service Pulse { fn pulse(hand: Hand, strength: f32, hz: f32, seconds: f32) }
pub service Show {
    fn eyes(rig: platform.Pose) -> platform.StereoCamera   // newer than the tick, and in the world
    fn state() -> XrState                                  // session, refresh rates, size of the boundary in m, foveation that the device can do
    fn set_refresh_rate(hz: f32) -> bool
    fn set_foveation(level: Foveation) -> bool
    fn set_panels(panels: [XrPanel])
}
pub struct XrPanel { pub texture: platform.TextureId, pub pose: platform.Pose, pub space: PanelSpace, pub size_m: core.V2, pub see_through: bool }
pub enum PanelSpace { World, Play, Head }
```

- **Poses for play are in `InputFrame.xr`,** in metres from the play space's floor, sampled for each tick. **All that is live is in `Show`,** and a rule that read it would not replay. So `tick` cannot call it: `DevModule` in [modules.blood](../../packages/cli/src/modules.blood), which today gives a module's layers to `tick` and `on_reload`, gets a list for `draw`. What a rule needs, such as the system's menu being open, is in `HostFacts`.
- **A take keeps the poses.** They are one more piece of each tick in `ticks.bin` ([tick_tape.blood](../../packages/observe/src/tick_tape.blood)), under a key that is the engine's: a version, then the fields as little-endian numbers. A piece of a wrong length or with a number that is not finite is refused. It is put back before the tick runs, also when seeking. Ticks that differ only in poses are not joined. Takes of before load with no headset. `followed_by` keeps `recentered` until a tick has seen it, and `after_tick` clears it. A replay and a trial run after a reload neither pulse nor change panels. Netcode sends commands of the game, and does not change.
- **Nothing invalid leaves the host.** A pose that is not valid keeps the last one that was, and its flag says so. When the system's menu has the focus, buttons and triggers are 0. `NaN` is refused.
- A target without XR gets `NullPulse` and `NullShow`, so that one game builds for the desktop, the web and Quest.
- `rig` puts the play space into the world; `rig.mul(pose)` does it for a hand, and `Pose.ray()` is where it points. Moving, snap turning and a vignette for comfort are the game's; the vignette of `PostProcess` works in every path.
- The pads of `SeatInput` are also filled: sticks, triggers, A, B, X and Y. Menus work before a game knows about VR.
- **Sound:** `rig.mul(head).listener()` gives a `Listener` that turns with the whole head. Our mixers pan by it and weaken with distance. In front and behind sound the same, and so do above and below; changing that is not part of this ADR.
- Bindings are suggested for Touch controllers and the simple controller. Hand tracking and eye tracking are not part of this.

**Panels are of two kinds.** One that belongs to the world, such as the wrist computer, is a mesh with a texture of `render_to`: fish and the camera hide it. One that must be sharp and may lie over everything, such as a pause menu, goes to `set_panels`: the compositor draws it. `gpu_bgpu` gets a copy from a texture into a borrowed image for this, with premultiplied alpha when `see_through`. A panel of the `World` is taken back through the `rig` of this frame's `eyes`. `ui.ray_on_panel(ray, pose, size_m, view_w, view_h)` gives the place and the distance where `aim` meets the front of either, for the `ui.View`'s pointer and to sort panels.

**The picture on the back of the camera** is a `render_to` with one `Camera`, before the eyes. It has one layer and may have every effect. `render_to_keep` would leave all that it was given to the eyes, also bloom and a flat interface, and also when it fails. So there is `Render.keep_shared`: after it, lamps, light and kept meshes stay, and look, post effects and interface are empty.

### `packages/openxr`

It owns the instance, session, spaces, swapchains and actions, and uses the Khronos loader, a **new native dependency** in `tools/build_deps.ts`, pinned by hash and in the optional profile. For Android it is built from the loader's source, [1.0.34 or later](https://developers.meta.com/horizon/documentation/native/android/mobile-openxr), whose Android code, as far as we read it, calls [classes of the system only](https://raw.githubusercontent.com/KhronosGroup/OpenXR-SDK-Source/main/src/loader/android_utilities.cpp). It is linked with `c++_static`, and its notices ship. ADR 0120's host gives the `JavaVM` and the activity, which are needed **twice**: for `xrInitializeLoaderKHR`, and in the chain of `xrCreateInstance`, as [`XR_KHR_android_create_instance`](https://raw.githubusercontent.com/KhronosGroup/OpenXR-Docs/main/specification/sources/chapters/extensions/khr/khr_android_create_instance.adoc) asks.

- **Device.** OpenXR says what it needs, makes the Vulkan instance and device together with what bgpu asks for, and `gpu_bgpu.Session.adopt` borrows them, with one queue for both. `openxr` destroys them, after `gpu_bgpu` has let go.
- **Images** of the swapchain are borrowed: `gpu_bgpu` neither presents nor destroys them. The order, for eyes and panels, is always acquire, wait, draw and submit, put into the layout that OpenXR wants, release, end the frame. An image that was acquired is released also when drawing failed. A wait that timed out is tried again with the same image. Views of a swapchain and work on it are gone before it is.
- **Color.** The images are sRGB where the runtime has them, and the last pass then writes linear light. Today's shaders encode by themselves, so they get a switch, and nothing is encoded twice.
- **A frame:** wait, begin, run the ticks that are due, ask for the eyes once, as late as possible, draw, end. `openxr` keeps the eyes as the runtime gave them, with their time and space, and gives **those** to `xrEndFrame`. Only the renderer gets them with the `rig` applied, or a turn of the player would bend the picture. Each frame that began is ended, with no layers when `shouldRender` is false, drawing failed or tracking is lost. The desktop's own pacing and its habit of showing the last frame again are off.
- **OpenXR's states lead, and not Android's:**

| State | What happens |
| --- | --- |
| `READY` | `xrBeginSession` |
| `SYNCHRONIZED` | Frames go on, without layers. The game stands still |
| `VISIBLE` | Frames are drawn. `HostFacts.overlay_open`, and buttons are 0 |
| `FOCUSED` | Play |
| `STOPPING` | `xrEndSession`, no more frames, `suspended`. Events are still read, and `READY` may come again |
| `LOSS_PENDING` | New session, spaces, swapchains and actions on the same device |
| The instance is lost | Save, and leave with a diagnostic, as the device goes with it |

  `onPause` writes saves and stops the sound, and **does not stop the frames**: those end with `STOPPING`. No time has passed for the game on resume.
- **The manifest of an XR target** adds the loader's two permissions and `<queries>` for the runtime's broker ([source](https://raw.githubusercontent.com/KhronosGroup/OpenXR-SDK-Source/main/src/loader/AndroidManifest.xml.in)), the `IMMERSIVE_HMD` category, and what [Meta's page](https://developers.meta.com/horizon/resources/publish-mobile-manifest/) asks for: the category `com.oculus.intent.category.VR`, `android.hardware.vr.headtracking`, `com.oculus.supportedDevices` (`quest3|quest3s`, or `supported_devices` under `[targets.quest.android]`), `excludeFromRecents` and `installLocation`.

### Stereo in `render`

`Render.render_stereo(eyes: StereoCamera, boxes, meshes, joints, debug_lines)`, beside `render_frame`. It counts as one pane for what `set_frame_*` gave. It takes no flat interface: `set_ui_draws` before it is refused with a diagnostic.

- **Rays.** With `L`, `R`, `D`, `U` as the tangents of a view's angles, with their signs, `right` and `up` are as long as half of `R-L` and `U-D`, and `frame.right.w = (R+L)/(R-L)` and `frame.up.w = (U+D)/(U-D)`, which are 0 today. `ray_through` is `ahead + right * (2u-1 + right.w) + up * (1-2v + up.w)`. `ahead` stays a unit vector, and a flat picture stays the same to the bit. Every lens block, ribbons, decals and outlines are looked at for the same mistake.
- **One submission, one pass, two layers.** Shadow maps, lamps, levels of detail and the order of see-through things are chosen once, from the middle of both eyes, and culling uses a volume that holds both.
- **Shaders get a second variant when cooked.** In it the five fields that differ (`view_proj`, `eye`, `ahead`, `right`, `up`) are read by `view_index`, and the scene's color and depth are `texture_2d_array`; shadow maps and a game's own textures are not. Helpers such as `scene_at` hide this, and the cook refuses a raw `textureLoad` of the scene in a stereo target, with the helper to use instead. Code is chosen by format **and** variant, in stripping, loading, reflection, pipelines, cache and reload, so the same shader can draw the camera's picture and the eyes in one frame. Only a target that has `openxr` or `xr_dev` among its packages cooks it.
- **Full path (PC):** the passes that there are now, with two layers each.
- **Quest path:** shadow maps, then one foveated scene pass in linear HDR with 2 or 4 samples; then **one** last pass for exposure, grade, tone curve, vignette and the eye's color format. A number of samples that the device cannot do is refused, not lowered.
- **`post_fx` on Quest** goes between them, `at: .Full` or `.Half`. Half size has two rectangles, one that it writes and one that it reads, so that `pane_uv` covers the whole picture, and is put back with the help of depth. An effect that reads depth makes the scene pass store it with all samples, and a small pass takes the nearest one of each pixel, for each eye. That costs memory traffic, and slice 5b measures it.
- **Refused on Quest** when asked for, in the quality **or** in a frame, with a `core.Diagnostic` that names the feature: occlusion, depth of field, bloom, a depth prepass, and what reads depth *during* the scene pass, such as soft particles and decals. Fog in the surface shaders works.

### Foveation

Each level is `Off`, `Low`, `Medium` or `High`. `PassDesc` gets `density: TextureId`.

- **From OpenXR:** the swapchain is made for a density map, its maps are listed, and the one that belongs to the acquired image is used. `gpu_bgpu` borrows it, as read only and already filled.
- **In bgpu** the patch is in more places than one: the public and core descriptors, its checks (the map is smaller than the pass and has one sample), barriers, the pass and its key, **the pass that pipelines are made against**, and framebuffers, whose lists of 17 attachments grow to 18. The attachment is loaded and [never stored](https://docs.vulkan.org/refpages/latest/refpages/source/VkRenderPassFragmentDensityMapCreateInfoEXT.html), which the helper for the others does.
- **On only** where the device was made with `fragmentDensityMap` and `fragmentDensityMapNonSubsampledImages`, and we know the map's layout and layers. Otherwise `Show.state` says so and the level stays `Off`, which draws without any map.

### Seeing what happens, and allocations

`SAUSAGE_XR=sim` under `sausage dev` gives two eyes, with the angles of a real headset, and hands on the mouse and keys. It is in `packages/xr_dev`, which `sausage check` refuses in a shipped app. `openxr.Session.describe` gives poses, states, missed frames and the time of each step as text and JSON, and the debug overlay draws hands, aim rays and the boundary. The pump of `openxr`, a tick with poses, and the recording of `render_stereo` have tests with `@budget(max_heap_allocs: 0)`.

## Rollout

| Slice | Scope / files | Needs | Acceptance proof | State |
| --- | --- | --- | --- | --- |
| 1 | bgpu sets viewport and scissor inside of the pass and tracks every discarded layer; layers, view masks and true sample counts in `platform.Gpu`, `gpu.Graph`, `gpu_bgpu`; both ABI numbers, SDL's C copies | — | A test of the order of commands. The probe as a test that **fails** on a wrong pixel, an error or a lost device, with 1, 2 and 4 samples, on lavapipe **and NVIDIA**. 2 samples are 2 in the attachment and the pipeline. Both layers survive store, discard and load. Old game libraries and backends are refused, and a game on SDL runs as before. If NVIDIA still faults, the slice is not done | planned |
| 2 | `Pose`, `XrInput`, `packages/xr`, its probe, `ticks.bin`, `DevModule` for `draw`, both ABI numbers | — | Hands that move while all buttons rest replay from disk, in a new process without a window, to the same state, also after a seek and beside a network session's piece. Takes of before load, broken pieces are refused. `recentered` is seen by one tick. `Show` in a `tick` does not compile | built |
| 3 | Rays past the middle; `render_stereo`, shader variants, `keep_shared`, full path; `packages/xr_dev` with the simulator | 1, 2 | With eyes that differ in place and are strongly skewed, also up and down, known points in the world land where a projection of its own says, and back. Each layer matches one eye drawn alone **with the same choices** within 2/255, with a `post_fx`, particles and glass. One shader draws a flat picture and the eyes in one frame, also after a reload. Flat pictures do not change. The ocean game's own shaders cook. A shipped app with `xr_dev` is refused. CPU time of a frame is at most 1.15 times that of one eye | built |
| 4 | `packages/openxr` on the desktop | 1, 2, 3 | Against Monado with simulated devices, without validation errors, and with the calls recorded: 0 and 3 ticks in a frame, lost tracking, lost focus (buttons are 0), a failed draw, `STOPPING`, a new session, and the same number of images and views afterwards. `xrEndFrame` gets the runtime's own eyes while the `rig` is turned. A known grey comes out as that grey. Then a PC headset | planned |
| 5a | Quest path, `post_fx` at half size | 3 | Each refused feature has a test. Depth is right on edges and where nothing was drawn, in both eyes, with 2 and 4 samples. Half size is right at the corners and with odd sizes | planned |
| 5b | The same on a Quest 3, drawn to textures, without OpenXR | 5a, ADR 0120 slices 1 and 2 | GPU time from Vulkan's timestamps, which `gpu_bgpu` learns to read, of the scene, the depth pass, the last pass, and **the ocean game's own effect** at full and half size. These numbers decide slice 9 | planned |
| 6 | OpenXR on Quest: loader, instance, manifest, lifecycle, colors, sound from the head | 4, 5b, ADR 0120 slices 1 to 3 | Starts cold as an immersive app. 72 Hz for 10 minutes, fewer than 1 in 1000 frames late. The system's menu, and the headset taken off and put on, give `overlay_open` and `suspended` as the table says. A sound on the left is on the right after turning around | planned |
| 7 | Foveation and its bgpu patch | 6 | A test scene shows fewer shaded pixels at the edge at each level and all of them in the middle, **by count, not by time alone**, and a right picture in both eyes, with 4 samples, resolve and depth. Two maps that differ are used with their own images. One hour at `High` without a crash, or the default stays `Off` | planned |
| 8 | Panels of both kinds, `ray_on_panel` | 4 | On a headset and in a test: a button on the wrist is pressed by ray, and a hand in front hides it. A pause menu of `set_panels` is pressed by ray, changes, lies over the world, and goes away | planned |
| 9 | The last pass, and a `post_fx` that reads only its pixel, in tile memory | 5b, 7 | Its own amendment, from slice 5b's numbers | undecided |
| 10 | All of it in one scene: water, a live picture on a held camera, wrist computer, sound | 6, 7, 8 | On a Quest 3 for 20 minutes at 72 Hz with 2 samples: fewer than 1 in 1000 frames late, also in the last 5 minutes. The same at 90 Hz is measured and written down, and is not promised | planned |

Slices 1, 2 and ADR 0120's slice 1 depend on nothing and can start together.

## Alternatives considered

- **Two passes, one for each eye:** works with `Viewport` today and needs only the new rays. It doubles draw calls on a mobile CPU. It stays as the reference of slice 3.
- **Tone curve, fog and gain in the surface shaders on Quest,** as this ADR first said. See-through things would blend after the curve, the sky and lines need the same again, and the game's effect cannot be written that way at all.
- **Tile memory from the start:** the best result by Meta's and Unity's account. It needs subpasses in bgpu and input attachments in its shader compiler, and cannot hold the part of the ocean effect that reads neighbours. First the numbers.
- **WebXR:** WebGPU in WebXR is not something we can rely on across headsets, and multiview and foveation are out of our hands there.
- **Meta's own SDK:** ties PC VR and other headsets to another path. All that is needed has an OpenXR extension.
- **Poses in a service only:** a smaller `InputFrame`, but every take of a VR game would be wrong in silence.
- **The XR services in `platform`:** every game would see it. It would break Rule A of ADR 0074.

## Limits & risks

- **Pre-mortem: layered multisampling does not work on NVIDIA,** and PC VR has no MSAA. *Mitigation:* slice 1 is not done while it faults, and slices 3 and 4 need it. Without the feature, one sample works there.
- **Pre-mortem: the game's look does not fit on Quest.** The ocean effect is 1,266 lines and was made for a desktop. Half size may not be enough. *Mitigation:* slice 5b measures before the work on OpenXR for Quest, and the game may need a cheaper effect of its own there whatever we do.
- **Pre-mortem: everything works in the simulator and makes people ill on a head.** Late eyes, wrong prediction or a wrong projection do that. *Mitigation:* skewed eyes in slice 3, a real headset in slice 4, and `describe` shows the age of the pose that was drawn.
- **Sound has no front and back,** see above. In a headset that is easier to notice than on a screen.
- **Colors may look too strong.** Quest screens show more colors than sRGB. Slice 6 finds out what the runtime takes ours for, and sets it with `XR_FB_color_space` if needed. We found no page that says it.
- **The bgpu patches** have to be carried through each update. They should be offered upstream, the order of viewport and pass first.
- **Screen-space effects** (occlusion, sharpening, outlines) can differ between eyes, which is tiring. They take the middle of the picture for `ahead` too. Each is looked at in slice 3 and is off in VR until then.
- Meta's performance numbers are its own, and for other engines.

## As built

### Slice 1

In work: all but the proof on NVIDIA is there.

- Recorded Vulkan calls and SPIR-V are the same with and without `MULTISAMPLE_ARRAY`, and NVIDIA's own compiler (driver 580.178.04) still makes other vertex shaders of them. Those of the runs that faulted name layer and viewport as inputs, which fits "Shader Program Header 9". It probably reads memory that it did not set; that is a conclusion, and not proven. The good runs of before may have been luck.
- **On 2027-01-01 the same was compiled nine times without drawing** (`--unproven --compile-only`, RTX 3070, 580.178.04, each with an empty cache). No fault came. The two vertex shaders that read `view_index` had 0, `0x800000`, `0x3800000` or `0x6000000` as the map of their system inputs, not by the number of samples but by chance. The others always had 0. So the compiled shader is wrong before anything is drawn, and a way around it can be looked for without drawing.
- **Why: NVIDIA's compiler and the point size (2027-01-01, driver 580.178.04).** A vertex shader for exactly two views, whose position depends on `view_index`, that writes a point size and has no varyings, gets another header in each process, or crashes the compiler. A C program without bgpu shows the same. bgpu wrote a point size into every vertex shader; pipelines with views now do so only for points. Since then 80 of 80 compilations with 1, 2 and 4 samples had steady headers, where 61 of 130 were wrong before. That this was the cause of Xid 13 is likely and not proven, as nothing was drawn. Views stay refused on NVIDIA until `stereo-nvidia` has passed. Points with views would still have the fault.
- So views are off unless a session asks for them with `gpu_bgpu.Views`, and are refused on NVIDIA unless it says `unproven: true`. `compat/checks.toml` has the way to prove it there, as `stereo-nvidia`.
- 2 samples with two layers are not proven: lavapipe here has 1, 4 and 8.
- Textures with layers have no mipmaps and no asynchronous reads.
- After both slices `SAUSAGE_API_VERSION` is 50 and `BACKEND_ABI` is 5.

### Slice 2

2026-12-31. As planned but for this:

- **`InputFrame` grew by 240 bytes,** from 440 to 680: three numbers, the head, and 25 numbers for each hand. `XrInput` and `StereoCamera` have no JSON and cannot be in a game's state, as Blood derives neither for a struct with an array. A `Pose`, an `XrHand` and an `EyeView` can. `observe.PosesView` is the JSON of an `XrInput`.
- **In memory the poses are in the input only.** The DVR, the tape and seeking keep whole inputs, so they have the poses already. Only `ticks.bin` has them as a piece of their own, which is taken out again when a take is read. Neither the game nor its session ever sees that piece, and a game may not keep bytes under its key (`keeper.engine_key`). A take in which no tick has a headset is byte for byte as before.
- **More is refused than numbers that are not finite:** a rotation whose length is not 1, and a trigger or a stick out of reach. In a take that is a fault. In live input the runner keeps the last poses that were fine, at rest, and tells it once (`xr.bad_pose`). The hosts of slices 3 and 4 still have to do it themselves, for a shipped app has no runner.
- **A recenter that did not happen is told again.** When the tick that heard of it trapped, or was cut away by playing on from the past, the next live tick hears it. So does the first one after a pause.
- **`DevModule` also got `native`.** `xr` has nothing to keep over a reload yet, so it is in the glue alone, with `NullPulse` and `NullShow`, and the program around the game does not change. Slice 3 puts `xr_dev` there. That a bridged module's layers for `draw` compile is proven with a fixture in `glue_build_tests.blood`. The draws of `[targets] editor` and `inspect` do not get `Show`.
- An engine from before this slice plays a take with poses without them, and does not say so: it does not know the key.

### Slice 3

2027-01-01. All of the proof is there, on lavapipe alone. Nobody has seen a picture of it on a head, and nothing was drawn with views on a GPU, as NVIDIA stays refused.

**How it was proven.**

- `tools/eyes.test.ts` plays `examples/eyes_proof`. Known points land within 0.4 pixels of where a projection of the proof's own has them, for a headset's eyes and for strongly skewed ones, and back. Each layer is byte for byte the eye drawn alone with the same choices, in 40 comparisons: two pairs of eyes and ten ways to draw, among them a `post_fx`, particles, glass, occlusion, outlines and a lens.
- CPU time of a frame is 0.93 to 1.02 times that of one eye in three runs, with 0, 1000 and 4000 more meshes. It is the time of the call that draws, in a release build on lavapipe, with each picture finished before the next begins, and the median of 30. It includes what lavapipe takes to record, and is no number for a headset's processor.
- `tools/xr_sim.test.ts` plays a small game with `sausage dev` and `SAUSAGE_XR=sim`, lets a new build take over, and has `sausage check` refuse `xr_dev`.
- All 17 shaders of a real game (lit surfaces, vertex hooks, a post effect, data and interface effects) cook for both eyes, unchanged.

**What is not as planned.**

- **Nobody writes `view_index`.** What is another for each eye has `@each_view` before it, in the engine's headers, and the cooker makes a second code of each shader. A game's shader that reads the scene with a plain `textureLoad` is mended by that too, and not refused. Only a game that names `xr` is cooked so, and a build ships the second code only with the package `openxr`.
- **Each pipeline has a twin** for passes with two layers, made with it. So a game's `prepare_pipeline` covers both, and a reload changes both.
- **The view that both eyes share lies a few centimetres behind them,** so that it holds all that either sees.
- **A flat interface does not stop the picture.** It is left out, and `render.flat_ui` tells it.
- `keep_shared()` is a call after `render_to_keep`. Particles, trails and decals stay as well.
- Flat pictures are byte for byte those of the commit before the slice: 20 on NVIDIA and 7 on lavapipe.
- Shafts of light are as strong as in the eye that sees less of them. `DebugView.Fights` shows nothing in two eyes.
- **Occlusion, sharpening and outlines are not off in VR.** Each eye gets what it gets alone. Whether the two are tiring together only a head can tell, in slice 4.
- **The simulator draws no panels.** It checks them and lists them; a compositor shows them in slice 8. It has no compositor's timing either.
- The game still hears the simulator's keys and mouse as its own.
- Tools see one flat view which holds what both eyes see: `sausage look`, the inspector and the search for flicker. `sausage look --window` has both eyes.
- `SausageExt` of a module also has `views`, `input` and `lines`, empty for all but a headset. `DevModule.native` of slice 2 is gone, as `xr` has its adapter now.
- `sausage cook` knows that a game is for a headset by what a sync has staged. In a checkout that was never synced it cooks for flat pictures, and the next `sausage dev` or build cooks again.
- `SAUSAGE_API_VERSION` is 52 and `BACKEND_ABI` is 7.

### Slice 4

2027-01-01. `packages/openxr` plays with Monado 25.1.0 and its simulated devices, on lavapipe alone. **No real headset was tried,** so the last sentence of the slice's proof is open, and nobody has seen a picture of it on a head. On NVIDIA views are still refused, so such a headset needs another GPU.

**How it was proven.** `tools/openxr.test.ts` plays `examples/openxr_proof`, and `tools/monado.ts` builds Monado for it from pinned sources, in a folder outside of the repository, without root. A layer between the two writes each OpenXR call down. Vulkan's validation with synchronization, and OpenXR's own, look at every run and say nothing.

- With 3 ticks in a frame each asks for the poses of its own moment, and the last one for those of when the frame is seen. With 0 ticks no pose is asked for, and a press in such a frame is heard once by the next tick.
- `xrEndFrame` gets the eyes of `xrLocateViews` to the last digit, in each frame, while the play space turns by 3 degrees a frame and the game draws from there.
- A hand that is lost stays where it was, without its flags. When the head is lost, is at `NaN`, or cannot be asked for, the frame ends without a layer and the next one is shown. So it does when a draw fails or is left out. Each image that was taken goes back.
- Seven calls that find the session lost, one after the other, give a new session each. So does a `LOSS_PENDING` after which the headset is gone for two tries. In each of the nine there are as many images and views as in the first, and at the end there are none.
- A grey of 16, 128 and 235 is that grey within 1 of 255 in the runtime's image, in both eyes: plain, with 4 samples and half the size, and through the post pass. Read back from the image, which the compositor is given; what it shows was not looked at, as it ran without a screen.
- From the 21st frame on, hearing events, waiting, sampling, ticks, pulses and the eyes allocate nothing, by a `@budget` that would trap. The draw and `gpu_bgpu`'s submit are not under it.
- A headset gets the Quest path of slice 5a when the game asks for it, with the same greys, also at half the size and through the post pass. Which path drew is read from its passes, and the test fails when the headset is given the full path instead.
- All of it again with the address sanitizer in the C code.
- Flat pictures are byte for byte those of the commit before: the 20 of `eyes_proof --flat`, on lavapipe.

**What the layer played, and Monado did not:** `VISIBLE` alone, as Monado takes the focus and the sight away together; `STOPPING` with `READY` after it; the loss of a session or the instance; frames that nobody sees; a late image; a recenter; a head without tracking. Hands, buttons, sticks, new sessions, pulses and the end that a game asks for were Monado's own.

**What is not as planned.**

- **The rules of a host are in `packages/xr/src/host.blood`:** what each state means, what a tick may hear of a pose, and the pad that menus take. They need no runtime, so they have tests that run everywhere. `packages/openxr` has no `test` of its own, as Blood links a package for that, and its loader is optional.
- **An app writes its loop itself,** in some 15 lines (`sausage guide headset`). Nothing in it can be in the wrong order: each call does nothing where nothing is to be done.
- **The image goes back into the runtime's layout with a submit of its own,** one for each frame that took an image. A pass that leaves it so would save that.
- **Only formats that take linear light are taken,** sRGB with 8 bits or floats with 16. Else the session is refused with `xr.no_format`. Dark steps or an encoding twice would be the other way.
- **Poses are told from the stage,** or else from the floor below where the head began, or from 1.5 m below the head where a runtime has neither.
- The loader is 1.1.67 and asks for version 1.0 of OpenXR, which every runtime has.
- Before a session is destroyed the GPU is waited for, also for the runtime's own work on our queue. Validation found Monado still at it.
- There is no window on the desktop that shows the eyes. Flat interfaces and the tools' overlay are not drawn. Panels are checked and not shown, which `xr.panels_not_shown` tells once, and `set_foveation` takes only `Off`: slices 8 and 7.
- `sausage check` refuses `openxr` for Android and the web. Slice 6 lifts that for Android.
- **Releases and the images of our CI now build every optional library** (`build_deps.ts --all`), as a release refuses to be packed without the library of a package. The loader was built on Linux only; Windows and macOS are for the first run of CI to show.
- Whether occlusion, sharpening and outlines are tiring in two eyes is still open, as it takes a head.
- `SAUSAGE_API_VERSION` and `BACKEND_ABI` did not change.

### Slice 5a

2027-01-01. All of the proof is there but one part: **2 samples in two layers**. Nothing ran on a headset, and no time was measured; that is slice 5b.

**How it was proven.** `tools/quest.test.ts` plays `examples/eyes_proof`. What has two layers ran on lavapipe alone.

- **Depth:** for two pairs of eyes and two sizes, the depth that an effect gets is at every pixel the nearest of the samples that the proof works out by itself, on edges and where nothing was drawn. Two faults put in on purpose were found: the last sample in place of the nearest (2346 wrong pixels), and putting back without depth (all 1044 pixels beside edges mixed).
- **Half size:** `pane_uv` is within 0.52 pixels of where it belongs in all corners, with even and odd sizes, and no pixel beside an edge has the effect of what lies on the other side.
- **2 and 4 samples:**

| Samples | Both eyes, two layers | One eye, one layer |
|---|---|---|
| 4 | lavapipe | lavapipe and NVIDIA |
| 2 | **not proven**: lavapipe has none, and NVIDIA may not draw views | NVIDIA |

  With 2 samples and two layers only the list of passes is tested, without a GPU. The shader takes the number of samples from the texture, so it is the same one for 2 and 4.
- **Each layer is byte for byte that eye alone,** in 32 comparisons. Fog in the surfaces is within 6 of 255 of fog in a pass for all but 99 of 90300 pixels.
- **Each refused feature has a test** in `quest_tests.blood`, for the quality and for a frame.
- Flat pictures (20 on NVIDIA, 20 on lavapipe) and 20 of both eyes on the full path are byte for byte those of 51aa6860.

**What a game writes.** `RenderQuality.quest()` is a quality with `path: .Quest` to begin with, and `PostFxDraw.at` is `.Full` or `.Half`.

**What is not as planned.**

- **What a frame asks for in vain does not stop the picture.** As with a flat interface in slice 3, it is left out, and `render.quest_path` names it. A quality that asks for it is refused, and the one before stays.
- **Soft particles are what a particle is by default,** so a game sets `flags` to 0 for the eyes or is told of it.
- **More is refused:** contact shadows, sun shafts, creases, sharpening, a `render_scale` above 100 and `Fsr1` below it. Each would take depth during the scene or one more pass.
- **The path is for `render_stereo` only.** A flat picture takes the full path whatever `path` says, and `.Half` is drawn in full there. The quality is one for all pictures, so a picture on the back of a camera that wants bloom or occlusion needs another quality set before it.
- **A surface shader of a game has to end with `fogged_solid`** to have fog here. One that does not compiles and stands without fog, and nothing tells it. Ink of a mesh with a vertex shader of its own has one fog value for a triangle.
- **Both layers of the samples are two textures for the shader,** as WGSL has no multisampled texture with layers. The cooker writes the choice between them.
- **Half size gives the effect's own picture back,** and not a difference to the scene, as an effect says only what color a pixel has. So detail of less than two pixels is lost under it, and putting back is a pass of full size. Whether that is faster than `.Full` is for slice 5b.
- **Depth leaves the tiles only when something reads it.** The cooker notes in a shader that it reads none. An effect cooked before this slice counts as one that does, and `.Half` always does.
- SDL is refused with `gpu.no_views`. Bgpu without views can draw one eye by itself.
- `SAUSAGE_API_VERSION` is 53, as `RenderQuality` and `PostFxDraw` grew. `BACKEND_ABI` stays at 7.

### Slice 5b

### Slice 6

### Slice 7

### Slice 8

2027-01-01. The test half of the proof is there. **Nothing ran on a headset**, and no time was measured.

**How it was proven.** The small game in `examples/panels_proof/room` has a computer on the left wrist and a pause menu, and the right hand presses both with its ray. Three hosts play it, and all that has two layers ran on lavapipe alone.

- **The simulator** (`tools/panels.test.ts`): pixels of both eyes beside the panel's own texture. A hand hides the computer, and does not hide the menu that it is nearer than. A press opens, changes and closes the menu. Panels of `World`, `Play` and `Head` are where a projection of the test has them, and one from behind is not there.
- **Monado** (`tools/openxr.test.ts`): **its null compositor cannot be read back.** The test judges by the layers that `xrEndFrame` got, and by the images of the panels, read after they were drawn and before they were given back. So how a compositor blends them, and how sharp they are, nobody has seen. The computer on the wrist is in the pixels of the runtime's own image of both eyes.
- **`sausage dev`**: the window shows the menu over both eyes, a new build goes on with it, and one that traps in its first tick changes no panel. A take with a press by ray plays twice to the same state.
- **What goes wrong**, by a layer between `openxr` and Monado: five calls that find the session lost, and one more as a panel gets its images, with as many images and views in each of the sessions; a late image; an image that is refused at each of its three steps; and a GPU without memory for what draws the panels. The image goes back in each case, and the next frame has the panel again.
- Faults put in on purpose were found: no rig, colors without alpha, images kept after a failed draw or a lost session, the first panels in place of the last, a panel that is hit from behind, and a trial that changes panels.

**What a game writes** is as decided. `ui.ray_on_panel` gives the place in pixels and the distance, so that the nearest of several panels gets the press.

**What is not as planned.**

- **The copy is a draw.** A target has straight alpha, and the image of a runtime may have another format or a smaller size, so a copy of bytes does not do. `gpu_bgpu.Session.fill_images` draws all panels in one submission, and multiplies with alpha in linear light. OpenXR leaves open in which space a runtime blends, so an edge that is half seen through needs a look on a headset.
- **Panels are shown only in frames in which the eyes were drawn.**
- **Of too many panels the last ones are shown,** as those lie on top, and `xr.panels_over_limit` tells of the others. `set_panels` itself refuses more than 15, as every runtime has 16 layers and the eyes are one.
- **A slot keeps its images for 90 frames** after its panel went, so that a menu that opens again waits for none. A texture of another size gets others at once, which waits for the GPU.
- **An image that the runtime did not take back costs its swapchain.** The panel gets another one, as the old one may never give an image again.
- **A panel takes no memory in a steady frame, and `bgpu` takes some now and then.** For each submission it makes its list of fences anew while an earlier one still runs. That is so for every submission of the engine.
- **The simulator draws panels after the post effects and blends them in display values,** and a compositor may do it in linear light. Panels that are set after `render_stereo` come one picture later there. The flat view of `sausage look` has none.
- `Session.draw_panels` and `Session.panel_image` are there for tests, which look at an image before the runtime has it.
- `SAUSAGE_API_VERSION` is 55, as the runner asks the module of the headset for its panels, and the table of `xr_dev` is of version 2. `BACKEND_ABI` stays at 8.

### Slice 10
