# Architecture Decision Records

| ADR | Title | Status |
|---|---|---|
| [0001](0001-three-ring-workspace-and-dependencies.md) | Three-Ring Capability Isolation & Standardized `sausage_world` | Accepted |
| [0002](0002-hot-state-and-checkpoint-spine.md) | Steady-Host 4-Tier Hot-Reload & Unifying Checkpoint Spine | Accepted |
| [0003](0003-two-tier-gpu-and-renderer.md) | Two-Tier Rendering (`sausage_gpu` + `sausage_render`) & Zero Game-Specific Fields | Accepted |
| [0004](0004-consumer-dependencies-and-sync.md) | Consumer Dependencies, Static Linking & `sausage sync` *(transitional for Blood sources)* | Accepted |
| [0005](0005-hot-reload-seam-as-built.md) | The Hot-Reload Seam as Built (`core.HotState` + `packages/host`) | Accepted |
| [0006](0006-native-backends-as-built.md) | The Native Backends as Built (`jolt`, `sdl3`, `net`) | Accepted |
| [0007](0007-gpu-and-render-as-built.md) | `gpu` and `render` as Built, and the Shader Contract | Accepted |
| [0008](0008-build-run-dev.md) | `sausage build`, `run` and `dev` | Accepted |
| [0009](0009-physics-snapshots.md) | Physics Snapshots | Accepted |
| [0010](0010-record-and-loop.md) | Record and Loop | Accepted |
| [0011](0011-ask-the-player.md) | Ask the Player | Accepted |
| [0012](0012-articulated-physics.md) | Articulated Physics | Accepted |
| [0013](0013-pictures-of-play.md) | Pictures of Play | Accepted |
| [0014](0014-game-options.md) | Game Options, Profiles, and Headless Presentation | Accepted |
| [0015](0015-rich-text-prompts-and-i18n.md) | Rich Text, Seat-Bound Input Prompts, Text Effects, and i18n | Accepted |
| [0016](0016-audio-as-built.md) | Sound as Built | Accepted |
| [0017](0017-asset-files.md) | Asset Files | Accepted |
| [0018](0018-unified-time-timelines-and-feel.md) | Unified Time, Clocks, Timelines, and Game Feel | Accepted |
| [0019](0019-areas-and-triggers.md) | Areas and Triggers | Accepted |
| [0020](0020-live-timeline-and-rolling-dvr.md) | Live Timeline Overlay and Rolling DVR | Accepted |
| [0021](0021-sound-cues-and-synth.md) | Sound Cues, Mix Snapshots, and Procedural Synth | Accepted |
| [0022](0022-vfx-particles-trails-decals.md) | VFX — Particles, Trails, Decals, and Budgeting | Accepted |
| [0023](0023-haptics-and-effect-bundles.md) | Haptics and Unified Effect Bundles | Accepted |
| [0024](0024-figures-as-text-files.md) | Figures as Text Files | Accepted |
| [0025](0025-camera-rig.md) | Camera Rig (Cinemachine-Lite) | Accepted |
| [0026](0026-controller-disconnect-ux.md) | Controller-Disconnect UX and Seat Lifecycle | Accepted |
| [0027](0027-scoped-assets-and-transitions.md) | Scoped Asset Unloading, Async Loading, and Transitions | Accepted |
| [0028](0028-save-data-and-storage-paths.md) | Save Data and OS Storage Paths | Accepted |
| [0029](0029-window-and-cursor.md) | Window, Display, and Cursor Niceties | Accepted |
| [0030](0030-dev-perf-hud-and-flight-recorder.md) | In-Game Dev Perf HUD, Perf-Channel Tapes, and Crash Flight Recorder | Accepted |
| [0031](0031-games-in-this-repository.md) | Games in This Repository | Accepted |
| [0032](0032-core-math-geometry-and-rng.md) | Core Math, Geometry Primitives, Picking, and Deterministic RNG | Accepted |
| [0033](0033-sdl3-input-and-os-wrappers.md) | SDL3 Input Extensions and Desktop OS Wrappers | Accepted |
| [0034](0034-windows-as-built.md) | Windows as Built | Accepted |
| [0035](0035-wgsl-shaders.md) | Shaders in WGSL, Compiled in Blood | Accepted |
| [0036](0036-ui-stage-transforms-canvas-and-fx.md) | 2D UI Stage, Affine Transforms, Clipping, Vector Canvas, and `ui_fx` Shaders | Accepted |
| [0037](0037-typography-precision-font-cooking-and-studio-harness.md) | Exact Type, Fonts as Text Files, and a Readable Dev Overlay | Accepted |
| [0038](0038-procedural-geometry-and-parametric-layout.md) | Ring 0 Procedural Geometry and Parametric Layout (`packages/geo`) | Accepted |
| [0039](0039-gltf-cooking-and-anim-rig-bridge.md) | glTF / `.glb` Asset Cooker and `anim` → `rig` Pose Drive Bridge | Accepted |
| [0040](0040-physics-shapes-kinematic-motion-and-colliders.md) | Physics Shapes, Kinematic Motion, and Static Mesh Colliders | Accepted |
| [0041](0041-material-samplers-uniforms-and-transparent-surfaces.md) | Per-Texture Samplers, Expanded Material Uniforms, and Transparent 3D Surfaces | Accepted |
| [0042](0042-game-dev-commands-and-domain-tape-records.md) | Game-Owned Dev Commands (`sausage x`) and Structured Domain Tape Records | Accepted |
| [0043](0043-show-and-data-assets.md) | The Show, and the Text Files of Effects | Accepted |
| [0044](0044-icon-sheets-turntables-and-baked-portraits.md) | Icon Sheets, Turntables and Baked Portraits | Accepted |
| [0045](0045-render-look-post-processing-and-quality.md) | The Look of a Frame: Sky, Fog, Shadows, Occlusion, Post-Processing, and Render Quality | Accepted |
| [0046](0046-opaque-mesh-batching.md) | Opaque Meshes Share Draw Calls in Any Order | Accepted |
| [0047](0047-kept-meshes-and-poses-on-the-gpu.md) | Meshes and Poses That Stay on the GPU | Accepted |
| [0048](0048-contact-impulses-from-the-solver.md) | Contact Impulses Come From the Solver | Accepted |
| [0049](0049-custom-vertex-shaders.md) | Custom Vertex Shaders for Meshes | Accepted |
| [0050](0050-audio-bus-graph-dsp-and-streaming.md) | Audio Bus Graph, Bus DSP, Streaming, and Push-PCM Voices | Accepted |
| [0051](0051-pipeline-preparation.md) | Pipelines Are Made Before They Are Drawn With | Accepted |
| [0052](0052-parametric-humanoid-starter-figure.md) | Parametric Humanoid Starter Figure (`packages/human`) | Proposed |
| [0053](0053-scripts-in-bun.md) | Repository Scripts Are TypeScript on Bun | Accepted |
| [0054](0054-compatibility-matrix.md) | A Compatibility Matrix Whose Results Expire | Accepted |
| [0055](0055-named-meshes-vertex-colors-and-own-files.md) | Meshes by Name, Vertex Colors, Files of a Game's Own, and JPEG | Accepted |
| [0056](0056-testing-what-changed.md) | Testing What a Change Can Reach | Accepted |
