# Sausage Documentation

Use this map to jump straight to what you need.

## Making a game

- **[Guides (all 38 topics)](../skills/sausage/references/README.md)** — Offline reference cards mirrored from `sausage guide <topic>`. Start with [`spine`](../skills/sausage/references/spine.md), [`play`](../skills/sausage/references/play.md), [`api`](../skills/sausage/references/api.md), and [`traps`](../skills/sausage/references/traps.md).
- **[Examples](../examples/README.md)** — 19 runnable sandboxes and reference projects, starting with [`fireflies`](../examples/fireflies/README.md).
- **[Ragball](../games/ragball/README.md)** — Full active-ragdoll showcase game built with `sausage new`.
- **[Upgrading Sausage](UPGRADE.md)** — Release-by-release migration notes (`sausage toolchain use <version>`).

## Driving Sausage with a coding agent

- **[Sausage Agent Skill](../skills/sausage/SKILL.md)** — Drop into your agent's skills folder alongside Blood's own skill (`skills/blood/SKILL.md`). Covers the headless dev loop, "Already Exists" package catalog, CLI contract, and common traps.
- **Machine-first CLI:** Pass `--json` to any `sausage` verb (`--jsonl` for `sausage dev`) and look up exact Blood signatures via `blood show --sig --docs <pkg>.<Symbol>`.

## Engine architecture & decisions

- **[ARCHITECTURE.md](ARCHITECTURE.md)** — Three-ring isolation, rendering, physics, hot-reload, observability, Blood toolchain management, and release architecture.
- **[AGENTS.md](../AGENTS.md)** — Working agreements, hard invariants, targeted verification, and shared-GPU rules for working inside this repository.
- **[All Architecture Decision Records (ADRs)](decisions/README.md)** — Full chronological index (0001–0109). Key starting ADRs by subsystem:

| Area | Key ADRs |
|---|---|
| Core & Three-Ring Architecture | [0001 Three-Ring Isolation](decisions/0001-three-ring-workspace-and-dependencies.md) · [0004 Consumer Sync](decisions/0004-consumer-dependencies-and-sync.md) · [0032 Core Math & RNG](decisions/0032-core-math-geometry-and-rng.md) · [0074 Core vs Optional Modules](decisions/0074-core-and-optional-modules.md) · [0083 Game Spine](decisions/0083-the-spine-of-a-game.md) |
| Hot-Reload, Dev Loop & Deck | [0002 HotState & Checkpoints](decisions/0002-hot-state-and-checkpoint-spine.md) · [0005 Hot-Reload Seam](decisions/0005-hot-reload-seam-as-built.md) · [0008 build/run/dev](decisions/0008-build-run-dev.md) · [0010 Record & Loop](decisions/0010-record-and-loop.md) · [0011 Ask the Player](decisions/0011-ask-the-player.md) · [0057 Dev Request/Reply](decisions/0057-dev-request-and-reply.md) · [0107 Dev Deck](decisions/0107-dev-deck.md) |
| Observability, DVR & Replays | [0013 Pictures of Play](decisions/0013-pictures-of-play.md) · [0020 Rolling DVR](decisions/0020-live-timeline-and-rolling-dvr.md) · [0084 Headless Replay](decisions/0084-headless-replay.md) · [0085 State Inspector](decisions/0085-state-inspector.md) · [0087 Decision Trace](decisions/0087-decision-trace.md) |
| Rendering, Shaders & Looks | [0003 Two-Tier GPU & Render](decisions/0003-two-tier-gpu-and-renderer.md) · [0035 WGSL Shaders](decisions/0035-wgsl-shaders.md) · [0045 Render Look & Post](decisions/0045-render-look-post-processing-and-quality.md) · [0047 Kept Meshes](decisions/0047-kept-meshes-and-poses-on-the-gpu.md) · [0109 Built-in Materials](decisions/0109-built-in-materials.md) |
| Physics, Figures & Procedural Geo | [0012 Articulated Physics](decisions/0012-articulated-physics.md) · [0024 Text Rigs](decisions/0024-figures-as-text-files.md) · [0038 Procedural Geo](decisions/0038-procedural-geometry-and-parametric-layout.md) · [0039 glTF & Anim→Rig](decisions/0039-gltf-cooking-and-anim-rig-bridge.md) · [0052 Parametric Humanoid](decisions/0052-parametric-humanoid-starter-figure.md) |
| Scenes, Editor, Nav & Jobs | [0081 Blueprints & Scenes](decisions/0081-blueprints-and-scenes.md) · [0082 Navigation & Steering](decisions/0082-navigation-and-pathfinding.md) · [0088 Scene Physics](decisions/0088-scene-physics.md) · [0093 Visual Editor](decisions/0093-visual-editor.md) · [0096 3D NavMesh Bake](decisions/0096-navmesh-from-3d-scenes.md) · [0100 Jobs & Effort Budgeting](decisions/0100-jobs-and-effort-budgeting.md) |
| UI, Text, Input, Audio & FX | [0015 Rich Text & i18n](decisions/0015-rich-text-prompts-and-i18n.md) · [0036 UI Stage & Canvas](decisions/0036-ui-stage-transforms-canvas-and-fx.md) · [0043 Show & Effect Bundles](decisions/0043-show-and-data-assets.md) · [0050 Audio Bus Graph & DSP](decisions/0050-audio-bus-graph-dsp-and-streaming.md) · [0058 Key Bindings & Pads](decisions/0058-game-key-bindings-pad-makers-and-key-labels.md) |
| Networking, Voice & Steam | [0062 Netlab Chaos](decisions/0062-netlab-chaos-and-multi-peer-harness.md) · [0068 Steamworks Shim](decisions/0068-steamworks-shim.md) · [0075 Voice Comms](decisions/0075-voice-comms.md) · [0079 Netcode](decisions/0079-netcode.md) · [0086 Online Under dev](decisions/0086-online-play-under-sausage-dev.md) |
| Packs, Saves & Releases | [0028 Saves & Storage](decisions/0028-save-data-and-storage-paths.md) · [0089 Content Packs & Mods](decisions/0089-content-packs-vfs-and-streaming.md) · [0094 Awards & Cloud Saves](decisions/0094-awards-stats-and-saves-in-the-cloud.md) · [0104 Releases & Toolchains](decisions/0104-releases-versioning-and-installation.md) |

Internal review memos live under [`reviews/`](reviews/).
