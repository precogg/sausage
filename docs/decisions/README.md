# Architecture Decision Records

<!-- Written by `bun tools/check_adrs.ts --write-index` from the header and the Rollout table of each ADR. Do not edit it: whoever merges writes it again. -->

How to write one is in [ADR 0092](0092-how-we-write-adrs.md); begin with [TEMPLATE.md](TEMPLATE.md).

**Built** counts slices: `2/5` is two of five. `—` is for older ADRs, which nobody has gone through: look into the ADR itself.

| ADR | Title | Status | Built |
|---|---|---|---|
| [0001](0001-three-ring-workspace-and-dependencies.md) | Three-Ring Capability Isolation & Standardized `sausage_world` | Accepted | — |
| [0002](0002-hot-state-and-checkpoint-spine.md) | Steady-Host 4-Tier Hot-Reload & Unifying Checkpoint Spine | Accepted | — |
| [0003](0003-two-tier-gpu-and-renderer.md) | Two-Tier Rendering (`sausage_gpu` + `sausage_render`) & Zero Game-Specific Fields | Accepted | — |
| [0004](0004-consumer-dependencies-and-sync.md) | Consumer Dependencies, Static Linking & `sausage sync` | Accepted | — |
| [0005](0005-hot-reload-seam-as-built.md) | The Hot-Reload Seam as Built (`core.HotState` + `packages/host`) | Accepted | — |
| [0006](0006-native-backends-as-built.md) | The Native Backends as Built (`jolt`, `sdl3`, `net`) | Accepted | — |
| [0007](0007-gpu-and-render-as-built.md) | `gpu` and `render` as Built, and the Shader Contract | Accepted | — |
| [0008](0008-build-run-dev.md) | `sausage build`, `run` and `dev` | Accepted | — |
| [0009](0009-physics-snapshots.md) | Physics Snapshots | Accepted | — |
| [0010](0010-record-and-loop.md) | Record and Loop | Accepted | — |
| [0011](0011-ask-the-player.md) | Ask the Player | Accepted | — |
| [0012](0012-articulated-physics.md) | Articulated Physics | Accepted | — |
| [0013](0013-pictures-of-play.md) | Pictures of Play | Accepted | — |
| [0014](0014-game-options.md) | Game Options, Profiles, and Headless Presentation | Accepted | — |
| [0015](0015-rich-text-prompts-and-i18n.md) | Rich Text, Seat-Bound Input Prompts, Text Effects, and i18n | Accepted | — |
| [0016](0016-audio-as-built.md) | Sound as Built | Accepted | — |
| [0017](0017-asset-files.md) | Asset Files | Accepted | — |
| [0018](0018-unified-time-timelines-and-feel.md) | Unified Time, Clocks, Timelines, and Game Feel | Accepted | — |
| [0019](0019-areas-and-triggers.md) | Areas and Triggers | Accepted | — |
| [0020](0020-live-timeline-and-rolling-dvr.md) | Live Timeline Overlay and Rolling DVR | Accepted | — |
| [0021](0021-sound-cues-and-synth.md) | Sound Cues, Mix Snapshots, and Procedural Synth | Accepted | — |
| [0022](0022-vfx-particles-trails-decals.md) | VFX — Particles, Trails, Decals, and Budgeting | Accepted | — |
| [0023](0023-haptics-and-effect-bundles.md) | Haptics and Unified Effect Bundles | Accepted | — |
| [0024](0024-figures-as-text-files.md) | Figures as Text Files | Accepted | — |
| [0025](0025-camera-rig.md) | Camera Rig (Cinemachine-Lite) | Accepted | — |
| [0026](0026-controller-disconnect-ux.md) | Controller-Disconnect UX and Seat Lifecycle | Accepted | — |
| [0027](0027-scoped-assets-and-transitions.md) | Scoped Asset Unloading, Async Loading, and Transitions | Accepted | — |
| [0028](0028-save-data-and-storage-paths.md) | Save Data and OS Storage Paths | Accepted | — |
| [0029](0029-window-and-cursor.md) | Window, Display, and Cursor Niceties | Accepted | — |
| [0030](0030-dev-perf-hud-and-flight-recorder.md) | In-Game Dev Perf HUD, Perf-Channel Tapes, and Crash Flight Recorder | Accepted | — |
| [0031](0031-games-in-this-repository.md) | Games in This Repository | Accepted | — |
| [0032](0032-core-math-geometry-and-rng.md) | Core Math, Geometry Primitives, Picking, and Deterministic RNG | Accepted | — |
| [0033](0033-sdl3-input-and-os-wrappers.md) | SDL3 Input Extensions and Desktop OS Wrappers | Accepted | — |
| [0034](0034-windows-as-built.md) | Windows as Built | Accepted | — |
| [0035](0035-wgsl-shaders.md) | Shaders in WGSL, Compiled in Blood | Accepted | — |
| [0036](0036-ui-stage-transforms-canvas-and-fx.md) | 2D UI Stage, Affine Transforms, Clipping, Vector Canvas, and `ui_fx` Shaders | Accepted | — |
| [0037](0037-typography-precision-font-cooking-and-studio-harness.md) | Exact Type, Fonts as Text Files, and a Readable Dev Overlay | Accepted | — |
| [0038](0038-procedural-geometry-and-parametric-layout.md) | Ring 0 Procedural Geometry and Parametric Layout (`packages/geo`) | Accepted | — |
| [0039](0039-gltf-cooking-and-anim-rig-bridge.md) | glTF / `.glb` Asset Cooker and `anim` → `rig` Pose Drive Bridge | Accepted | — |
| [0040](0040-physics-shapes-kinematic-motion-and-colliders.md) | Physics Shapes, Kinematic Motion, and Static Mesh Colliders | Accepted | — |
| [0041](0041-material-samplers-uniforms-and-transparent-surfaces.md) | Per-Texture Samplers, Expanded Material Uniforms, and Transparent 3D Surfaces | Accepted | — |
| [0042](0042-game-dev-commands-and-domain-tape-records.md) | Game-Owned Dev Commands (`sausage x`) and Structured Domain Tape Records | Accepted | — |
| [0043](0043-show-and-data-assets.md) | The Show, and the Text Files of Effects | Accepted | — |
| [0044](0044-icon-sheets-turntables-and-baked-portraits.md) | Icon Sheets, Turntables and Baked Portraits | Accepted | — |
| [0045](0045-render-look-post-processing-and-quality.md) | The Look of a Frame — Sky, Fog, Shadows, Occlusion, Post-Processing, and Render Quality | Accepted | — |
| [0046](0046-opaque-mesh-batching.md) | Opaque Meshes Share Draw Calls in Any Order | Accepted | — |
| [0047](0047-kept-meshes-and-poses-on-the-gpu.md) | Meshes and Poses That Stay on the GPU | Accepted | — |
| [0048](0048-contact-impulses-from-the-solver.md) | Contact Impulses Come From the Solver | Accepted | — |
| [0049](0049-custom-vertex-shaders.md) | Custom Vertex Shaders for Meshes | Accepted | — |
| [0050](0050-audio-bus-graph-dsp-and-streaming.md) | Audio Bus Graph, Bus DSP, Streaming, and Push-PCM Voices | Accepted | — |
| [0051](0051-pipeline-preparation.md) | Pipelines Are Made Before They Are Drawn With | Accepted | — |
| [0052](0052-parametric-humanoid-starter-figure.md) | Parametric Humanoid Starter Figure (`packages/human`) | Accepted | yes |
| [0053](0053-scripts-in-bun.md) | Repository Scripts Are TypeScript on Bun | Accepted | — |
| [0054](0054-compatibility-matrix.md) | A Compatibility Matrix Whose Results Expire | Accepted | — |
| [0055](0055-named-meshes-vertex-colors-and-own-files.md) | Meshes by Name, Vertex Colors, Files of a Game's Own, and JPEG | Accepted | — |
| [0056](0056-testing-what-changed.md) | Testing What a Change Can Reach | Accepted | — |
| [0057](0057-dev-request-and-reply.md) | Requests to the Running Game, in the Project's Own Words | Accepted | — |
| [0058](0058-game-key-bindings-pad-makers-and-key-labels.md) | Key Bindings of a Game's Own, the Maker of Each Seat's Pad, and What Is Printed on a Key | Accepted | — |
| [0059](0059-shared-focus-dialogs-and-headless-navigation.md) | Shared Focus, Dialogs, Lists of Panes, and Directions Without Drawing | Accepted | — |
| [0060](0060-kept-meshes-values-of-a-frame-and-stretch.md) | Values of Their Own for Kept Meshes in Each Frame, and a Stretch Along Each Axis | Accepted | — |
| [0061](0061-pane-layers-and-lamp-falloff.md) | A Layer Over Each Pane's Finished Picture, and How Each Lamp Falls Off and Gleams | Accepted | — |
| [0062](0062-netlab-chaos-and-multi-peer-harness.md) | A Network in the Test Process, and a Host With Its Guests Side by Side (`packages/netlab`) | Accepted | — |
| [0063](0063-variable-fonts-tabular-figures-gpos-kerning-and-glyph-outlines.md) | Western European Letters, Variable Fonts, Tabular Figures, GPOS Kerning, and Outlines as Data | Accepted | — |
| [0064](0064-asset-presence-shared-shader-parts-and-shipped-assets.md) | Asking Whether an Asset Is There, Shader Parts From Another Folder, and Assets That Do Not Ship | Accepted | — |
| [0065](0065-vertex-glow-and-shape-keys.md) | Vertices That Glow, and the Shape Keys of a Mesh | Accepted | — |
| [0066](0066-text-paint-and-keyed-motion.md) | Text With an Outline, a Shadow and a Shader From Its Style, and Things That Go to Their New Place by Themselves | Accepted | — |
| [0067](0067-text-entry-in-the-state-and-controls-the-game-draws.md) | Text Entry That Lives in the Game's State, and Controls the Game Draws | Accepted | — |
| [0068](0068-steamworks-shim.md) | Steamworks Behind `platform.Online`, and Steam's Relay Behind `platform.Net` (`packages/steam`) | Accepted | — |
| [0069](0069-shaders-for-direct3d-12-and-metal.md) | Shaders for Direct3D 12 and Metal | Accepted | — |
| [0070](0070-ribbons-for-each-pane.md) | A Strip for Each Pane's Eye, From One Trail | Accepted | — |
| [0071](0071-each-load-its-own-across-reloads.md) | Each Load Is Its Own, and a Build Takes Over What the Last Had as a Whole | Accepted | — |
| [0072](0072-a-game-seats-its-own-pads.md) | A Game That Seats Its Own Pads, the Same Under `sausage dev` as in the Program That Ships | Accepted | — |
| [0073](0073-host-environment-and-platform-facts.md) | Host Environment, Form Factor, and Platform Facts (`platform.Host`) | Accepted | — |
| [0074](0074-core-and-optional-modules.md) | Core vs. Optional Engine Modules | Accepted | — |
| [0075](0075-voice-comms.md) | Optional In-Game Voice Comms (`packages/voice` + `packages/voice_native`) | Accepted | — |
| [0076](0076-a-world-that-starts-anew.md) | A Physics World That Starts Anew | Accepted | — |
| [0077](0077-events-that-every-reader-hears-once.md) | Events That Every Reader Hears Once (`world.Events`) | Accepted | — |
| [0078](0078-a-state-machine-and-a-grid-for-neighbours.md) | A State Machine and a Grid for Neighbours (`time.Machine`, `world.SpatialGrid2D`) | Accepted | — |
| [0079](0079-netcode.md) | Snapshots, Inputs and Seats Over a Network (`packages/netcode`) | Accepted | — |
| [0080](0080-a-poll-that-knows-what-waits.md) | A Poll That Knows What Waits for the Next Tick | Accepted | — |
| [0081](0081-blueprints-and-scenes.md) | Dual-Parity Blueprints and Scenes (`packages/scene`) | Accepted | — |
| [0082](0082-navigation-and-pathfinding.md) | General Navigation, Pathfinding and Local Steering (`packages/nav`) | Accepted | — |
| [0083](0083-the-spine-of-a-game.md) | The Spine of a Game: One Way to Put the Parts Together | Accepted | — |
| [0084](0084-headless-replay.md) | A Recorded Take Is a Test (`sausage loop run`, `tape diff`, `test --max-allocs`) | Accepted | — |
| [0085](0085-state-inspector.md) | The State of the Running Game, by Path (F10, `sausage dvr state`, `dvr diff`) | Accepted | — |
| [0086](0086-online-play-under-sausage-dev.md) | Online Play Under `sausage dev`: a Note and a Tape | Accepted | — |
| [0087](0087-decision-trace.md) | Who Chose What, and Why (`observe.decide`, `dvr timeline`, `--at`) | Accepted | — |
| [0088](0088-scene-physics.md) | Bodies and Areas out of a Scene (`packages/scene_physics`), and What a Collider Weighs | Accepted | — |
| [0089](0089-content-packs-vfs-and-streaming.md) | Content Packs (`.patty`), Layered VFS, Modding, and Optional Delivery | Accepted | all |
| [0091](0091-steps-of-figures.md) | Steps Up, Down, Sideways and Back (`packages/human`) | Accepted | yes |
| [0092](0092-how-we-write-adrs.md) | How We Write ADRs | Accepted | 1/2, 1 undecided |
| [0093](0093-visual-editor.md) | Visual Scene Editor Kit and Agent-First Authoring (`packages/edit`) | Accepted | all |
| [0094](0094-awards-stats-and-saves-in-the-cloud.md) | Awards and Stats (`packages/awards`), and Saves in the Cloud (`save.CloudSync`) | Accepted | yes |
| [0095](0095-sealed-play-over-enet.md) | Sealed Play over ENet: a Join Code Proves Both Ends, and Every Datagram Is Encrypted | Accepted | 2/9 |
| [0096](0096-navmesh-from-3d-scenes.md) | A NavMesh Out of a 3D Scene (`packages/nav_bake`) | Accepted | 3/6, 2 deferred |
| [0097](0097-gpu-compressed-pictures.md) | Pictures as GPU Blocks, Made When a Game Is Built | Accepted | 0/6, 6 deferred |
| [0098](0098-lamp-shadows.md) | Shadows of Lamps: a Fixed Number by Quality, Kept While Nothing Moves | Accepted | yes |
| [0099](0099-one-reader-of-packs.md) | One Reader of Packs: C Gets Only the Pieces | Accepted | all |
| [0100](0100-jobs-and-effort-budgeting.md) | Effort Budgets, Steppable Jobs, and Bounded Async Lanes | Accepted | 5/6, 1 undecided |
| [0101](0101-hot-state-save-and-load.md) | `core.HotState` Owns Binary Save and Load | Accepted | all |
| [0102](0102-external-history.md) | Rewinding a game with external state | Accepted | 0/5 |
| [0103](0103-fixed-windows-and-visible-pane.md) | Fixed windows and the visible pane of a UI stage | Proposed | yes |
| [0104](0104-releases-versioning-and-installation.md) | Releases, Versioning, and Toolchain Installation | Accepted | 7/8 |
| [0105](0105-frame-projection.md) | A frame as text without a GPU | Accepted | 0/2 |
| [0106](0106-state-predicates.md) | `dvr expect` and `dvr until` on state paths | Accepted | no |
| [0107](0107-dev-deck.md) | The deck, one place for everything `sausage dev` shows | Accepted | 5/8 |
| [0108](0108-private-vulkan-screen.md) | Present Vulkan frames from a private screen texture | Accepted | yes |
| [0109](0109-built-in-materials.md) | Standard, Stylised and Unlit mesh materials | Accepted | yes |
| [0110](0110-metal-shaders-by-default.md) | Metal Shaders by Default | Accepted | yes |
| [0111](0111-build-once-tag-last.md) | Fast CI, Prebuilt Containers, and Build-Once Releases | Accepted | 3/5 |
| [0112](0112-procedural-textures.md) | Procedural Textures and PBR Map Baking (`packages/tex` and `packages/tex_bake`) | Accepted | 0/6 |
| [0113](0113-bounded-smooth-voxels.md) | Bounded Smooth Voxel Volumes, Surface Nets Extraction, and Volumetric Spatial Queries (`packages/voxel`) | Accepted | 0/5, 1 deferred |
| [0114](0114-web-stack.md) | Composable Backend Ingredients, Pure-Blood Default Preset, and Browser Targets | Accepted | 10/11, 1 undecided |
| [0115](0115-held-world-inspection.md) | Held World Inspection, Free Camera, and Subject Picking (`packages/inspect`) | Accepted | 1/5 |
| [0116](0116-ui-primitives-controls-and-headless-probes.md) | UI Primitives, Optional Composite Controls, and Headless UI Probes | Accepted | 6/7, 1 deferred |
| [0117](0117-custom-post-fx-and-data-render-targets.md) | Custom post effects and data render targets | Accepted | all |
| [0118](0118-async-render-target-readback.md) | Asynchronous render target readback | Accepted | all |
| [0119](0119-opt-in-mp3-audio.md) | Optional MP3 clips and streaming | Accepted | all |
| [0120](0120-android-target.md) | An Android Target (`packages/android_host`, APKs Without Gradle) | Accepted | 0/6, 1 deferred, 1 undecided |
| [0121](0121-openxr-stereo-and-6dof.md) | VR Through OpenXR: One Pass for Both Eyes, Foveation, and Tracked Hands (`packages/xr`, `packages/openxr`) | Accepted | 2/11, 1 undecided |
| [0122](0122-touch-input.md) | Touch Input: Fingers in the Tick, One Owner for Each, and Sticks on the Glass | Accepted | 2/14, 6 deferred |
