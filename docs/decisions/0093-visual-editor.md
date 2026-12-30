# ADR 0093: Visual Scene Editor Kit and Agent-First Authoring (`packages/edit`)

- **Date:** 2026-12-25
- **Status:** Accepted
- **Accepted:** 2026-12-25, by the user, with the recommendation of every open question
- **Builds on:** [ADR 0001](0001-three-ring-workspace-and-dependencies.md), [ADR 0008](0008-build-run-dev.md), [ADR 0017](0017-asset-files.md), [ADR 0020](0020-live-timeline-and-rolling-dvr.md), [ADR 0032](0032-core-math-geometry-and-rng.md), [ADR 0036](0036-ui-stage-transforms-canvas-and-fx.md), [ADR 0057](0057-dev-request-and-reply.md), [ADR 0059](0059-shared-focus-dialogs-and-headless-navigation.md), [ADR 0067](0067-text-entry-in-the-state-and-controls-the-game-draws.md), [ADR 0074](0074-core-and-optional-modules.md), [ADR 0081](0081-blueprints-and-scenes.md), [ADR 0085](0085-state-inspector.md), [ADR 0086](0086-online-play-under-sausage-dev.md), [ADR 0088](0088-scene-physics.md)
- **Settles:** Part 4 of [ARCHITECTURE.md §6.0](../ARCHITECTURE.md) and `packages/edit`
- **Amended by:** [ADR 0101](0101-hot-state-save-and-load.md) (the engine's types save with `core.HotState` and no longer derive `bind.Pack`), [ADR 0115](0115-held-world-inspection.md) (`FlyOrbitCam`, `CamGrab`, `CamMove`, `CamSpec`, and fixed-direction framing move to `packages/inspect` and are shared via `edit → inspect`)

## Open questions (all answered as recommended)

1. **Where does the interactive viewport run?**
   *Recommendation: opt-in inside `sausage dev` (`F4` or `sausage editor`, an alias for `sausage dev --edit`), offline and held, backed by a small game `editor/` package linked only into `.sausage/dev/glue`.* Reuses hot-reload, cooking, DVR, and `sausage look` without duplicating `app/src/main.blood`, while keeping `runner` free of scene code and `app/` clean.
2. **Who owns disk writes and undo history?**
   *Recommendation: every cooperating writer (CLI, viewport helper, and `cook --fix`) executes the same Ring 1 `packages/edit` code under one advisory project lock (`.sausage/edit/doc.lock`) with history on disk (`.sausage/edit/history.jsonl`); `sausage dev` only watches files.* Avoids blocking edits behind `sausage dev`'s single-threaded compile loop ([dev.blood:247](../../packages/cli/src/dev.blood#L247)), survives traps/reloads, and eliminates a second write path.
3. **Require an explicit game `editor/` binding package?**
   *Recommendation: yes, for interactive editing — two concrete functions (`editor.view` and `editor.draw`) in `[targets] editor = "editor"`.* Headless CLI editing needs no binding; `look` does. Generate defaults only if several games repeat the same wiring.
4. **Hotkey to toggle Edit Mode:**
   *Recommendation: unmodified `F4` (ignored when `MOD_ALT` is held; plus `sausage editor` and an injectable test key).* `F5`–`F10` are taken ([frame.blood:142](../../packages/runner_core/src/frame.blood#L142)), `F1`–`F12` are already stripped from game input ([frame.blood:200](../../packages/runner_core/src/frame.blood#L200)), and `F11` collides with desktop fullscreen.
5. **How should undo behave after an external edit (Vim, `git checkout`)?**
   *Recommendation: per-key undo with conflict refusal (`edit.undo_conflict`), conditional on `--tx` or a distinct `--author` — no whole-file snapshot restore and no `--force`.* Undo passes cleanly over unrelated external edits, refuses if any touched key or removed subtree changed externally, and invalidates redo on any fresh edit.

## Context

[ADR 0081](0081-blueprints-and-scenes.md) and [ADR 0088](0088-scene-physics.md) provide `.bp.toml`/`.scene.toml` authoring, surgical `scene.patch_toml`, 3-way reload, read-only `level.glb#scene` mounting, and `packages/scene_physics`. What is missing is spatial inspection, visual feedback from arbitrary cameras, and mouse/CLI authoring that keeps text files canonical.

### Verified engine ground truth & doc-vs-code gaps

- **Scene & patching:** `scene.patch_toml` ([patch_toml.blood:277-330](../../packages/scene/src/patch_toml.blood#L277-L330)) preserves comments and rounds `at` (1 mm), `turn` (0.01°), `scale` (0.001), but removing the last key of an explicit `overrides.<key>` or `parts.<part>` table leaves an empty header. `resolve.blood:464` ([resolve.blood:464](../../packages/scene/src/resolve.blood#L464)) composes turns as `Rz·Ry·Rx`, which `core.EulerOrder` ([math.blood:191](../../packages/core/src/math.blood#L191), only `Yxz`/`Xyz`) does not match; `resolve_scene` ([resolve.blood:819](../../packages/scene/src/resolve.blood#L819)) stops at its first error. `ResolvedEntry.provenance` ([resolve.blood:607-636](../../packages/scene/src/resolve.blood#L607-L636)) records flattened facet leaves only — not `at`, `turn`, `scale`, `variant`, `parent`, `attach`, `snap`, or `params.*` — and `ResolvedEntry` has no runtime-origin flag or removed-entry list. `toml_read.blood:195,212-219,282-288` ([toml_read.blood:195](../../packages/scene/src/toml_read.blood#L195)) nests mounted blueprint part overrides at `subscenes.<alias>.overrides.<key>.parts.<part>.overrides.*`, and `at` on a socketed entry warns `scene.socket_offset` without moving it.
- **Cooker & ship guard:** `packages/cook/src/scene.blood:61` ([scene.blood:61](../../packages/cook/src/scene.blood#L61)) keeps scene loading private, and `cook --fix` ([scene.blood:295](../../packages/cook/src/scene.blood#L295)) writes scene files without a lock. `packages/cli/src/main.blood:230-315` has no `editor` verb, `project.blood:50-56,93` refuses `[targets] editor` and `[dev.editor]`, and `dev_in_ship` ([build.blood:78-90](../../packages/cli/src/build.blood#L78-L90)) does not yet block `edit` or `editor/` despite [guide.blood:13](../../packages/cli/src/guide.blood#L13) claiming `editor/` cannot ship. (`packages/bridge` and `packages/client` listed in [ARCHITECTURE.md §4.1](../ARCHITECTURE.md) also do not exist.)
- **Rendering, bounds & UI:** `DebugLine` renders X-ray (`depth_test: 0u32`, [pipelines.blood:153,161](../../packages/render/src/pipelines.blood#L153)). `geo.MeshBuilder.from_gsm2` ([gsm2.blood:105](../../packages/geo/src/gsm2.blood#L105)) decodes `GSM2`/`GSM3`/`GSM4` bytes. `ui.project_world` and `ui.screen_to_world_ray` ([project.blood:14-36](../../packages/ui/src/project.blood#L14-L36)) match the renderer via `platform.view_axes` ([camera.blood:13](../../packages/platform/src/camera.blood#L13)). `ui.Context<Msg: Copy>` ([view.blood:36](../../packages/ui/src/view.blood#L36)) requires copyable messages; `ui.text_input` is single-line with no selection (ADR 0067). `house.scene.toml:82` gives the `camera` marker `radius = 16.0`, and any positive sphere containing the ray origin returns `0` ([geometry.blood:88-90](../../packages/core/src/geometry.blood#L88-L90)).
- **Runner, dev & ABI:** `HOT_ABI` is `3u32` ([hot_guest.blood:8](../../packages/core/src/hot_guest.blood#L8)) with optional symbol lookup ([image.c:325](../../packages/host/csrc/image.c#L325)); `SAUSAGE_API_VERSION` is `34u` ([sausage_api.h:14](../../packages/guest/csrc/sausage_api.h#L14)). Runner stdin drops lines > 1 MB (`runner.line_too_long`, ADR 0057). `Play.frame` ticks before draw ([frame.blood:232-258](../../packages/runner_core/src/frame.blood#L232-L258)), skips `draw` when halted ([frame.blood:253](../../packages/runner_core/src/frame.blood#L253)), forces `window.hold_cursor(true)` while paused ([frame.blood:295](../../packages/runner_core/src/frame.blood#L295)), and lets `F8` ([controls.blood:42](../../packages/runner_core/src/controls.blood#L42)) and `F5` ([main.blood:303](../../packages/runner/src/main.blood#L303)) resume/branch independently. A trap loses the state or state+show ([hot_guest.blood:120](../../packages/core/src/hot_guest.blood#L120)), leaving the instance unusable ([session.blood:142](../../packages/host/src/session.blood#L142)); `start_again` replaces the instance on reload and skips halted games ([main.blood:202](../../packages/runner/src/main.blood#L202)). `sausage dev`'s watch loop blocks on `d.build()` ([dev.blood:247](../../packages/cli/src/dev.blood#L247)).

---

## Research

Evidence separates **(1) documented mechanisms**, **(2) practitioner reports & empirical benchmarks**, and **(3) engineering judgment**. Every external link was opened and verified HTTP 200 on 2026-12-25.

### 1. Documented mechanisms
- **Unity:** [Prefab Instance Overrides](https://docs.unity3d.com/Manual/PrefabInstanceOverrides.html) show blue bars with per-property Revert/Apply. [`Undo.RecordObject`](https://docs.unity3d.com/ScriptReference/Undo.RecordObject.html) requires pairing with `PrefabUtility.RecordPrefabInstancePropertyModifications` or override tracking breaks. In Unity 6000.7, [Domain Reloading](https://docs.unity3d.com/Manual/DomainReloading.html) is off by default, using `[AutoStaticsCleanup]` codegen for statics.
- **Unreal Engine:** [One File Per Actor (OFPA)](https://dev.epicgames.com/documentation/en-us/unreal-engine/one-file-per-actor-in-unreal-engine) externalizes actors under `__ExternalActors__` to avoid whole-map checkout locks, at the cost of opaque GUID filenames. [`TransactObject`](https://dev.epicgames.com/documentation/unreal-engine/BlueprintAPI/Transactions/TransactObject?lang=en-US) snapshots explicitly enrolled objects rather than requiring manual inverse math, so unenrolled mutations are missed.
- **Godot:** Built on its own UI, exposing [`@tool`](https://docs.godotengine.org/en/stable/tutorials/plugins/running_code_in_the_editor.html), [`EditorUndoRedoManager`](https://docs.godotengine.org/en/stable/classes/class_editorundoredomanager.html), and [Inspector plugins](https://docs.godotengine.org/en/stable/tutorials/plugins/editor/inspector_plugins.html).
- **Bevy:** [Discussion #5043](https://github.com/bevyengine/bevy/discussions/5043) and [#7100](https://github.com/bevyengine/bevy/discussions/7100) keep the editor optional; [`bevy_remote` (BRP)](https://docs.rs/bevy_remote) separates live inspection/mutation behind JSON-RPC 2.0.
- **Lightweight & specialized editors:** [Defold](https://defold.com/manuals/editor/) uses local-first plain-text files built for Git; [LDtk](https://ldtk.io/) and [Tiled](https://www.mapeditor.org/) pair schemas with readable JSON/text; [TrenchBroom](https://trenchbroom.github.io/) pairs 3D-first snapping with FGD schemas; [Dear ImGui](https://github.com/ocornut/imgui) and [ImGuizmo](https://github.com/CedricGuillemet/ImGuizmo) run inside the engine's render loop, with ImGuizmo sizing handles in clip space (`mGizmoSizeClipSpace / rightLength`, [`ImGuizmo.cpp`](https://github.com/CedricGuillemet/ImGuizmo/blob/master/src/ImGuizmo.cpp)).
- **Agent MCP servers:** [Blender MCP](https://github.com/ahujasid/blender-mcp) exposes `bpy` with no built-in undo (its README warns users to save); [Unity MCP](https://github.com/CoplayDev/unity-mcp) documents in [`tools-reference.md`](https://github.com/CoplayDev/unity-mcp/blob/beta/unity-mcp-skill/references/tools-reference.md) that `batch_execute` does **not** roll back earlier commands if a later one fails.

### 2. Practitioner reports & empirical studies
- **Level-designer priorities:** In a [Game Developer roundtable](https://www.gamedeveloper.com/design/level-design-in-a-day-an-expert-roundtable-q-a), practicing level designers emphasize fast prop iteration and adjustable camera speed.
- **Text-scene merge validation:** Community tools [`tscnlint`](https://github.com/mobiuscode-com/tscnlint) and [`tscnmerge`](https://github.com/derkork/tscnmerge) exist specifically to catch semantic reference breakage after plain-text Git merges of Godot `.tscn` files.
- **Play-mode capture pitfalls:** Unreal developers report simulated actors failing to persist under Keep Simulation Changes ("No properties were saved", [Epic Forums](https://forums.unrealengine.com/t/keep-simulation-changes-not-works/1086001)).
- **Time-travel scoping:** Tomorrow Corporation's tools author ([tech demo & comment #10009](https://tomorrowcorporation.com/posts/how-we-make-games-at-tomorrow-corp-our-custom-tools-tech-demo#comment-10009)) records live state snapshots for scrubbing but declined timeline forking as unjustified complexity.
- **Agent studies:** In [GameDevBench](https://arxiv.org/abs/2602.11103) (333 tasks), visual feedback raised GPT-5.4 from **41.1% to 52.0%**. In [Code4Scene](https://arxiv.org/abs/2609.36777) (170 Unreal scenes), Spatial Composition was the weakest category for every agent and **34.2%** of edits that hit their target introduced unintended changes elsewhere.
- **Missing evidence:** No reliable survey quantifies which monolithic editor features developers leave *unused* daily; our exclusions below are engineering judgment grounded in Sausage's text-first invariants.

### 3. Engineering judgment for Sausage
1. **Agents need seeing, spatial queries, and safe scoped edits first** (GameDevBench's visual lift; Code4Scene's 34.2% collateral-edit rate). Read-only `look`/`query`/`pick` therefore precedes mutations.
2. **All-or-nothing single-file batches and per-key undo** give Sausage guarantees current MCP bridges lack.
3. **Never write `.glb`, and never build modeling, CSG, docking, or cloud co-edit** — Blender, Git, `[subscenes.*]`, and text editors own those jobs.

---

## Decision

### 1. Rings, Ownership, and Ship Isolation

| Package / Target | Ring | In `app/`? | Owns |
| --- | --- | --- | --- |
| `packages/core`, `scene`, `cook` | 0 / 1 | `core`, `scene` yes; `cook` no | Slice 1 groundwork: `EulerOrder.Zyx`, editor-only `SourceTarget`/transform provenance/`RemovedEntry` (stripped from cooked ship JSON), `scene.problems_of`, narrow empty-header pruning in `patch_toml`, bounded candidate-overlay cross-scene preflight. |
| `packages/edit` | **Ring 1** (optional, dev-only, `caps: []`) | **NO** | Pure Blood ops, closed Postel wire decoder, per-key undo engine, `FlyOrbitCam`, CPU `pick_ray` + `mesh_aabb`, analytical `Gizmo`, `packages/ui` Outliner/Inspector (`UiAction: Copy`). Zero FFI, zero `std.sys.Fs` in core ops. |
| `packages/cli` (`sausage edit`, `sausage editor`) | **Ring 1** (dev-only) | **NO** | Single-lock persistence (`.sausage/edit/doc.lock`, `history.jsonl`, pending recovery), cross-scene preflight, CLI commands, `glue.blood` optional `sausage_game_edit`, `project.blood` `[targets] editor`, `dev_in_ship` blocking `edit`/`editor/`/`[targets] editor`. |
| `packages/runner` + `packages/host` | **Ring 2** (dev-only) | **NO** | Thin transport only: optional `sausage_game_edit` lookup (`HOT_ABI` stays `3u32`), `F4` held offline mode + plain pause without DVR, opaque `keep` persistence, `Session.rewind` trap recovery + `Ctrl+Z`, `look` frame capture. **Zero `scene`/`edit` dependency.** |
| Consumer `editor/` (`[targets] editor = "editor"`) | **Ring 1** (dev-only) | **NO** | Concrete `editor.view(s, show)` and `editor.draw(s, mut show, view, cam, lines)` functions (~15 lines). |

### 2. Core Data Model, Closed Wire Decoder & Game Binding

The declarations and `sandbox_scene` binding below were compiler-checked against Blood 0.0.19 and the real `examples/sandbox_scene` packages with a proposed `game.draw_scene` signature (`ok: check`, zero warnings); Slice 2b extracts `draw_scene` from [examples/sandbox_scene/game/src/show.blood:144](../../examples/sandbox_scene/game/src/show.blood#L144).

```blood
namespace edit

@derive(Copy, Eq, std.Json) pub enum Space { World, Local }
@derive(Copy, Eq, std.Json) pub enum EditTarget { LevelOverride, SourceFile }
@derive(Copy, Eq, std.Json) pub enum DeleteChildren { Refuse, Cascade, Unparent }
@derive(Copy, Eq, std.Json) pub struct CamSpec { pub eye: core.V3 = core.V3 { y: 4.0f32, z: 8.0f32 }, pub target: core.V3 = core.V3 {}, pub fov_deg: f32 = 45.0f32, pub roll_deg: f32 = 0.0f32 }
@derive(Copy, Eq)           pub enum UiAction { SelectRow { index: u32 }, ToggleFold { index: u32 }, SetMode { mode: u8 }, SetSpace { local: bool }, ToggleSnap, RevertField { field_index: u32 }, Undo, Redo, Resume }

// Slice 1 groundwork types in packages/scene (HotState required by ResolvedEntry; Pack too, until ADR 0101)
@derive(Copy, Eq, std.Json, core.HotState) pub enum TargetKind { Placement, SubsceneOverride, PartOverride, MountedPartOverride }
@derive(Eq, std.Json, core.HotState)       pub struct SourceTarget { pub file: str = "", pub table: str = "", pub nested_overrides: bool = false, pub kind: TargetKind = .Placement, pub base: core.Transform = core.Transform {}, pub uses: u32 = 1u32 }
@derive(Eq, std.Json, core.HotState)       pub struct Origin { pub file: str = "", pub table: str = "", pub field: str = "" }
@derive(Eq, std.Json, core.HotState)       pub struct RemovedEntry { pub path: str = "", pub by_file: str = "", pub table: str = "" }

@derive(Eq, std.Json) pub struct FieldVal { pub key: str = "", pub value_toml: str = "" }
@derive(Eq, std.Json) pub enum Mutation {
    Place { key: str = "", bp: str = "", variant: str = "", at: core.V3 = core.V3 {}, turn: core.V3 = core.V3 {}, scale: core.V3 = core.V3 { x: 1.0f32, y: 1.0f32, z: 1.0f32 }, parent: str = "", attach: str = "", snap: scene.SnapMode = .Socket, stand_on: str = "", params: Vec<FieldVal> = [], data: Vec<FieldVal> = [] }
    Move { paths: Vec<str> = [], at: Option<core.V3> = .None, turn: Option<core.V3> = .None, scale: Option<core.V3> = .None, stand_on: str = "", space: Space = .World, relative: bool = false }
    SetField { path: str = "", field: str = "", value_toml: str = "" }
    ClearOverride { path: str = "", field: str = "" }
    Delete { paths: Vec<str> = [], children: DeleteChildren = .Refuse }
    Duplicate { paths: Vec<str> = [], offset: core.V3 = core.V3 { x: 1.0f32 }, include_children: bool = true }
    Reparent { path: str = "", parent: str = "", attach: str = "", snap: scene.SnapMode = .Socket, keep_world: bool = true }
}
@derive(Eq, std.Json) pub enum Op {
    Discover
    Inspect { path: str = "" }
    Query { text: str = "", tag: str = "", facet: str = "", data_kind: str = "", within: Option<core.Aabb> = .None, near: Option<core.V3> = .None, radius: f32 = 0.0f32, offset: u64 = 0u64, limit: u64 = 200u64 }
    Pick { sx: f32 = 0.0f32, sy: f32 = 0.0f32, view_w: f32 = 1280.0f32, view_h: f32 = 720.0f32, cam: CamSpec = CamSpec {} }
    Mutate { op: Mutation }
    Batch { label: str = "", ops: Vec<Mutation> = [] }   // mutation-only: no Undo or nested Batch
    Undo { tx_id: str = "" }
    Redo
}
@derive(Eq, std.Json) pub struct Envelope { pub id: str = "", pub author: str = "", pub base_rev: str = "", pub target: EditTarget = .LevelOverride, pub dry_run: bool = false, pub op: Op = .Discover }
@derive(std.Json)     pub struct MovedEntry { pub path: str = "", pub world: core.Transform = core.Transform {} }
@derive(std.Json)     pub struct ApplyReceipt { pub doc_rev: str = "", pub committed: bool = false, pub cooked: bool = false, pub applied: bool = false, pub captured: bool = false, pub tick: u64 = 0u64, pub build: u64 = 0u64, pub scene: str = "", pub game_problems: Vec<core.Diagnostic> = [] }
@derive(std.Json)     pub struct Reply {
    pub ok: bool = true, pub scene_ok: bool = true, pub doc_rev: str = "", pub tx_id: str = ""
    pub touched_files: Vec<str> = [], pub placed_keys: Vec<str> = [], pub affected: Vec<MovedEntry> = []
    pub warnings: Vec<core.Diagnostic> = [], pub remaining: Vec<core.Diagnostic> = []
    pub receipt: Option<ApplyReceipt> = .None, pub data: std.json.Value = .Null
}
@derive(std.Json) pub struct SceneSnapshot { pub scene_asset: str = "", pub entries: Vec<scene.ResolvedEntry> = [], pub worlds: Vec<core.Transform> = [], pub runtime_keys: Vec<scene.InstanceKey> = [], pub problems: Vec<core.Diagnostic> = [] }
@derive(std.Json) pub struct ViewportKeep { pub cam: CamSpec = CamSpec {}, pub cam_speed: f32 = 6.0f32, pub selection: Vec<str> = [], pub mode: u8 = 0u8, pub local_space: bool = false, pub snap_on: bool = true, pub snap_step: f32 = 0.25f32, pub writing: ui.Writing = ui.Writing.new(), pub active_input: ui.TextBuf = ui.TextBuf.new("") }
```

**Closed Postel wire decoder (`edit.decode_envelope`):** Walks `std.json.Value` directly (never `@derive(std.Json)` on untrusted input), rejects unknown fields with `core.Diagnostic` (`did_you_mean` + `op_index` in `Batch`), accepts `[x, y, z]` / `{x, y, z}` and yaw-only `turn: 90`, and refuses an empty `Move` (none of `at`, `turn`, `scale`, `stand_on`). All revisions/IDs (`doc_rev`, `base_rev`, `tx_id`) are opaque hex strings. `Reply.data` is `{total, entries: [{path, key, world, bounds, facets, data_kind}]}` for `Query` (`near` measures to bounds), `{hits: [{path, t, point}]}` nearest-first for `Pick`, the entry with its `targets` for `Inspect`, and `{blueprints, schema, doc_rev}` for `Discover`.

**Concrete game binding (`examples/sandbox_scene/editor/src/main.blood`):**
```blood
namespace editor
pub fn view(s: game.GameState, show: game.GameShow) -> edit.SceneSnapshot {
    edit.SceneSnapshot { scene_asset: "levels/house.scene.toml", entries: s.level.entries.clone(), worlds: [s.world_of(i) for i in 0..s.level.entries.len()], runtime_keys: [scene.InstanceKey.of(game.WATCHER)], problems: show.problems.clone() }
}
pub fn draw(s: game.GameState, mut show: game.GameShow, view: core.Rect, cam: platform.Camera, lines: [platform.DebugLine]) needs { platform.Render } {
    game.draw_scene(s, mut show, view, cam, lines)   // `v.ctx.draws.submit()` runs right before `draw` so UI panels compose in one `render_frame`
}
```

### 3. Single-Lock Writes, Crash Recovery, Preflight, Targets & Per-Key Undo

- **Conditional writes & single lock:** Every mutation and batch requires `base_rev`, captured at gesture start or returned by discovery. After acquiring `.sausage/edit/doc.lock` (`flock`), recompute the revision from canonical paths, source bytes, redirects, schema, and model inputs used by the operation. Reject a mismatch (`edit.stale_revision`) before computing patches, and recheck before rename. `cook --fix` shares `doc.lock`. A batch targeting multiple files is refused before writing (`edit.many_files`). `sausage dev` only watches files and cooks/swaps as today. *(Non-cooperating editors ignore advisory locks; hash checks catch conflicts, though a check-then-rename race cannot exclude a simultaneous external save.)*
- **Crash-safe pending recovery:** Persist a complete pending record containing request ID, transaction, file, before/after hashes, and inverse changes before renaming the candidate. Atomically persist committed history before clearing pending. On every lock acquisition recover pending first: a matching committed ID needs no action; before-hash means discard; after-hash means finalize once; anything else fails with `edit.recovery_conflict` without writing. Ignore incomplete unpublished records. Retrying a committed request returns its original transaction.
- **Cross-scene preflight & broken-scene repair:** Build reverse dependencies from current sources, validate each affected root once per candidate batch reusing parsed inputs, and enforce a project-wide preflight work limit (refusing incomplete validation). Slice 1 adds `scene.problems_of(name, files, opts) -> Vec<core.Diagnostic>`: it resolves like `resolve_scene`, but leaves out what is refused and goes on. If a scene was **already broken**, an edit is accepted when every problem after it was there before, compared by `code`, file, and `field`, not by line. The reply has `scene_ok: false` and the rest in `remaining`. What does not resolve has no `SourceTarget`, so `ClearOverride` and `Delete` find its table by its path in the open scene's text.
- **Structured targets & socket safety:** `ResolvedEntry.targets: Vec<SourceTarget>` goes from the open scene inwards: the first is `LevelOverride`, the last `.scene.toml` is `SourceFile`. A blueprint's own file is no target until `ApplyToBlueprint`. `base` is the place in the world that the table's `at` and `turn` count from. `uses` counts how often the open scene mounts the file. `Provenance.chain` becomes `Vec<Origin>`. `.glb` files are never written. `patch_toml` performs pruning of `overrides.<key>` and `parts.<part>` headers that a removal left empty, never of a facet or `[data]` table. Moving a socketed entry with `snap = "socket"` fails with `edit.socket_locked` unless `snap = "relative"` is requested or detached. `stand_on` places an entry's bottom AABB face flush on another entry's top AABB.
- **Per-key undo/redo:** Without `--author`, `undo` needs `--tx` (require `--tx` unless the caller supplies a distinct author identity on both mutation and history commands). Persist transaction status. Undo requires the recorded postimage of every affected key or removed subtree, including presence and attached text; for a removed table, `before_toml` is its source text with its comments and the header it stood before, and undo puts that text back there. Redo requires the corresponding preimage, and any fresh edit clears redo. Apply either direction under the same lock, validation, and recovery protocol; refuse mismatches (`edit.undo_conflict`) or repeated application (no `--force`). Unrelated edits survive.
- **Live receipts:** `editor.view(s: game.GameState, show: game.GameShow)` reports `show.problems.clone()`. Dev publishes the source revision associated with each cooked generation. Runner acknowledges that generation, active scene, build, and tick after successful game adoption. Refusal returns `committed=true, applied=false` and diagnostics. Superseded revisions, timeout, and traps cannot claim application or capture. Carry `doc_rev` in `ApplyReceipt`.

### 4. Held Offline `F4` Viewport Inside `sausage dev`

- **Held & offline:** Enter before input accumulation. While editing, suppress ticks, tape transitions (`F5`), and timeline controls (`F8`), including injected commands. Use plain pause whenever no DVR checkpoint exists. Edit Mode is refused online (`edit.online_unsupported`). Discard pending editor input on exit and restore prior pause and cursor state.
- **Runner/glue carrier:** `sausage_game_edit` runs in place of `p.game.draw` at [frame.blood:253](../../packages/runner_core/src/frame.blood#L253), taking JSON `{keep, doc_path, doc_rev, reply}` and answering `{keep, commit, relative_cursor}`. The runner stores `keep` (`ViewportKeep`) as text that it does not read, runs `sausage edit` as a process with `commit` (an `Envelope`), and passes the reply to the next call. `sausage dev` writes immutable `doc-<rev>.json` after each cook and names it in the `assets` command (parsed only when `doc_rev` changes). `editor.view` is called once per new instance. `window.hold_cursor` ([frame.blood:295](../../packages/runner_core/src/frame.blood#L295)) releases only while `relative_cursor` is true.
- **Trap recovery:** The runner takes a checkpoint when Edit Mode opens and after each reload. After a trap in `sausage_game_edit` it turns Edit Mode off and uses `Session.rewind` to go to that checkpoint in a new instance. If a scene edit traps `on_reload`, `Ctrl+Z` undoes the transaction applied last, whoever made it (`sausage edit undo --tx ID`). A changed asset then makes the runner `rewind` to `last_checkpoint`, as `start_again` refuses a halted game.
- **Picking, gizmos & preview:** `pick_ray` tests cooked-mesh OBBs (preserving world-space `t` under non-uniform scale), collider shapes, and 0.25 m icon handles for markers/lights; ignore marker and light handles whose centers are behind the near plane or whose pick volumes contain the ray origin. Translate/Rotate gizmos scale in clip space, snap from drag-start baseline, draw via X-ray `DebugLine` + `ui.Canvas`, and preview drags with wireframe outlines (including children) without touching `Kept` GPU batches. Warmed `FlyOrbitCam.step`, `pick_ray`, `Gizmo.update/emit`, and virtualized Outliner/Inspector frames require `@budget(max_heap_allocs: 0)`.

### 5. CLI Interface (`sausage edit` and `sausage editor`)

```sh
sausage editor [--scene PATH]                                         # alias for `sausage dev --edit`
sausage edit discover [SCENE] [--json]                                # {blueprints, schema, doc_rev}
sausage edit inspect  [SCENE] PATH [--json]                           # entry with targets & Origin provenance
sausage edit query    [SCENE] [--text W] [--tag T] [--facet F] [--kind K] [--near X,Y,Z --radius R] [--within ...] [--offset N --limit N] [--json]
sausage edit pick     [SCENE] --xy X,Y --view W,H --cam EX,EY,EZ,TX,TY,TZ [--fov D] [--roll D] [--json]
sausage edit look     [SCENE] [OUT.png] [--cam ...] [--frame PATH...] [--overlays bounds,markers,sockets,colliders,labels] [--json]
sausage edit batch    SCENE --base-rev REV --file FILE|- [--author NAME] [--look OUT.png --frame affected] [--dry-run] [--json]
sausage edit place|move|set|clear|dup|delete|reparent SCENE --base-rev REV [--target override|source] [--author NAME] [--look OUT.png --frame affected] [--dry-run] [--wait] [--json]
sausage edit undo     [SCENE] (--tx ID | --author NAME) [--json]
sausage edit redo     [SCENE] [--author NAME] [--json]
```

### 6. What We Do NOT Build & What Waits for Use

- **Never built in `packages/edit`:** 3D modeling/UVs/rigging/animation/blockouts (Blender owns `.glb` and read-only `level.glb#scene`), code/shaders/bulk text refactors (text editor & Git), CSG/terrain sculpting, visual node graphs, multi-window OS docking, cloud co-editing, arbitrary live `GameState` mutation (`sausage request`, ADR 0057; F10 stays read-only, ADR 0085), or Godot-style `@tool` execution.
- **Later, when use asks for it:**
  - `ApplyToBlueprint` (trigger: repeated manual override copying; prereq: multi-file prepared preimage/postimage recovery journal).
  - `CaptureLive` — settled root poses first, then game-approved range-checked `Init` `[data]` (trigger: physics-stacked prop authoring).
  - Simultaneous play + edit (trigger: live AI/physics editing; prereq: pre-tick input interception + tape invalidation policy).
  - Blueprint Palette, `PanelExt`, marquee selection, socket snap, `--turntable`, keymap presets, and `patch_toml` table rename (trigger: second level-authored game).

---

## Alternatives Considered

| Alternative | Why it lost |
| --- | --- |
| **A. Standalone `editor/` binary only** | Duplicates `app/src/main.blood` and loses hot-reload, DVR, and `sausage look`. (`packages/edit` still works standalone if wanted.) |
| **B. Editor inside `packages/runner`** | Bloats Ring 2 `runner` with `scene`/`toml`/UI for procedural games and cannot render custom game cameras/shaders. |
| **C. `sausage dev` as write server** | `dev.blood:247` blocks its watch loop on `d.build()`, stalling edits during builds/errors. One `flock` + disk journal is simpler and always available. |
| **D. Whole-file snapshot undo + `--force`** | Blocks undo on unrelated external edits and risks clobbering Git/Vim edits. Per-key/subtree inverse patches survive unrelated edits and refuse true conflicts. |
| **E. Stored closures / runtime trait objects** | Blood 0.0.19 rejects stored closures. Concrete `editor.view` / `editor.draw` functions compile cleanly. |
| **F. GPU color-ID picking or live-mesh drag** | Color-ID stalls GPUs and fails Ring 1 tests; live-mesh drag breaks on `Kept` GPU batches. CPU picking + outline preview are zero-stall and headless-testable. |
| **G. MCP server as primary interface** | Extra server lifecycle before operations exist; `sausage edit --json` works from any shell/agent/CI and can sit behind a thin MCP wrapper later. |

---

## Rollout Plan

Each slice is one standalone agent task with an acceptance proof.

```text
1 (groundwork + ship guard) ── 2a (query, pick) ── 2b (binding, look) ── 3a (edit, lock, undo) ── 3b (pictures of changes) ── 4 (F4 viewport) ── 5 (inspector, outliner)
```

| Slice | Where | Deliverable & Acceptance Proof | State |
| --- | --- | --- | --- |
| **1. Scene & Cook Groundwork + Ship Guard** | `packages/core`, `scene`, `cook`, `cli` (`build.blood`, `project.blood`) | `EulerOrder.Zyx` + nearest-turn helper matching `resolve.blood:464`; `SourceTarget` (with `base`, `Pack`/`HotState`), transform/variant/param `Origin` provenance, `RemovedEntry`, and `scene.problems_of`; pruning of `overrides.<key>` and `parts.<part>` headers that a removal left empty (never facet/`[data]`); bounded cross-scene candidate preflight in `packages/cook`; `project.blood` accepts `[targets] editor`; `dev_in_ship` blocks `edit`/`editor/`/`[targets] editor`. **Proof:** `Zyx` round-trip tests (`[20,30,0]`, `[36,180,0]`, yaw `135`); `sandbox_scene` tests for `west.crate_1.lid` `SourceTarget`, empty-override pruning, `store.crate_2` break in `house.scene.toml`, and two dangling overrides mended one at a time in either order; `sausage check` ship-guard test. | built |
| **2a. Read-Only Query & Pick** | `packages/edit` (`mesh_bounds`, `pick`, `wire`), `packages/cli` (`edit.blood`) | `mesh_aabb` (reusing `geo/src/gsm2.blood`, cached by content hash), deterministic CPU `pick_ray` (world-distance `t`, 0.25 m icon handle ignoring near-plane/origin-containing handles), closed `decode_envelope` and `Reply.data` schemas for `Discover`/`Inspect`/`Query` (`near` to bounds)/`Pick`, and `sausage edit discover\|inspect\|query\|pick --json`. **Proof:** `@budget(max_heap_allocs: 0)` on `pick_ray`; `sandbox_scene` test confirming rays from `camera` (`radius = 16.0`) pick scene props instead of the camera marker; headless `discover`, `inspect`, `query --near`, and `pick` tests. | built |
| **2b. Game Binding, Optional Export & `look`** | `packages/cli/src/glue.blood`, `host`, `runner`, `sandbox_scene/game/src/show.blood`, `sandbox_scene/editor/` | `glue.blood` optional `sausage_game_edit` + host lookup (`HOT_ABI` 3); `draw_scene` factored out of `sandbox_scene/game/src/show.blood`; `sandbox_scene/editor/` (`editor.view(s, show)` + `editor.draw`); `sausage edit look` driving running `sausage dev` (also `--headless`) through `editor.draw` (`edit.no_game` / `edit.no_binding`). **Proof:** headless `sausage edit look` PNG test on `sandbox_scene` (custom camera, `--frame`, bounds/marker/collider/label overlays) + `edit.no_game`/`edit.no_binding` tests. | built |
| **3a. Edit Ops, Lock, Crash Recovery & Per-Key Undo** | `packages/edit` (`ops`, `doc`, `undo`), `packages/cli` (`edit.blood`), `packages/cook` (`fix` lock) | Mutations (`Place`, `Move` with `stand_on`, `SetField`, `ClearOverride`, `Delete`/`DeleteChildren`, `Duplicate`, `Reparent`, `Batch`), mandatory `base_rev`, `.sausage/edit/doc.lock` (shared with `cook --fix`), pending/committed crash recovery, `scene.problems_of` broken-scene repair, bounded cross-scene preflight, per-key/subtree `history.jsonl` undo/redo, `ApplyReceipt` with `doc_rev` + `game_problems`. **Proof:** 4-command agent test on `sandbox_scene` (`discover` → `batch` 20 explicit-key placements returning `doc_rev`, ordered keys, `affected` world transforms, and `tx_id` → correction against `doc_rev` → conditional `undo --tx`); 4 crash-recovery tests (death before prep, before rename, after rename, after history publish); negative tests for typos, stale `base_rev`, `edit.many_files`, `edit.socket_locked`, broken-scene repair, and conflict vs. non-conflict undo/redo. | built |
| **3b. Pictures & Receipts of Changes** (after 2b) | `packages/cli` (`edit_change.blood`, `edit_receipt.blood`, `edit_look.blood`), `packages/runner` | `--look OUT.png --frame PATH\|affected` and `--wait` on every change, and `applied`, `captured`, `tick`, `build` and `game_problems` in the receipt. **Proof:** the agent test of 3a with a picture of the 20 placements from its second command. | built |
| **4. Held `F4` Viewport & Gizmos** | `packages/edit` (`cam`, `gizmo`, `viewport`), `runner`, `cli/src/dev.blood` | `sausage editor` (`sausage dev --edit`), held offline mode (suppress ticks/F5/F8/injected cmds; plain pause if `--dvr 0`; refused online), `{keep, doc_path, doc_rev, reply}` carrier + `doc-<rev>.json`, `Session.rewind` trap recovery + halted `Ctrl+Z`, `FlyOrbitCam`, clip-space Translate/Rotate gizmos with baseline snapping and outline preview. **Proof:** `examples/dev_proof -- --edit` (sim/tape unchanged, pick+drag commits under `doc.lock`, camera/selection survive scene & code reloads, mid-drag CLI edit cancels drag, editor trap rewinds cleanly, `sausage build` links zero `edit`/`editor/` symbols); `@budget(max_heap_allocs: 0)` on `FlyOrbitCam.step` & `Gizmo.update/emit`; `compat/checks.toml` entry. | built |
| **5. Inspector & Outliner Panels** | `packages/edit` (`outliner`, `inspector`), `cli/src/guide.blood` | Virtualized `packages/ui` Outliner (search, fold, `.glb#scene`/`(runtime)` badges) and Schema-Driven Inspector (facets, `scene.Schema`, `[params]`, `[variants]`, override bars from `Origin` provenance, inline `ClearOverride`, `LevelOverride`/`SourceFile` toggle with `uses`), `UiAction: Copy`, persisted `ui.Writing`/`ui.TextBuf`; `sausage guide edit`. **Proof:** headless `v.dump_tree()` / `ui.nav_step` tests, `@budget(max_heap_allocs: 0)` on 500-entry frame, and half-typed text surviving reload. | built |

---

## As built

### Slice 1

Another shape than the draft's, and why:

- **`Origin` for every value.** `at`, `turn`, `scale`, `parent`, `attach`, `snap`, `bp`, `variant` and `params.*` have a chain now, too. The last one names the table and field that `TomlPatch.remove` takes. A change to a list ends in `tags_add` or `tags_remove`. The text of `sausage cook --show` is what it was, and its JSON has `targets` and `removed` besides.
- **The nearest turn is by degrees.** `scene.degrees_of(turn, near)` gives the angles closest to those in the file, so writing what was read changes no byte. `.Zyx` gives exactly 90 for a yaw of 90, which is its pole. The other orders are as they were.
- **`problems_of` is the resolver itself,** which goes on where it stopped before, and not a second one. `resolve_partly` gives the things without a mistake besides, with their targets, so that a broken scene can still be shown. A file with 200 mistakes counts as one that nobody can read.
- **A comment keeps a table.** `overrides.<key>` and `parts.<part>` go with the last thing in them, unless somebody wrote a comment above the header, on it, or between its keys. What was empty before is left alone.
- **`cook.preflight(setup, name, text, limit)`** needs nothing written. It finds the scenes that depend on a file the way the cooker does (`Library.reach`), and gives `new_problems` and `remaining`. The `uses` of `refs.blood` name assets and not scenes, so they are no help there. More than 5,000 files or 200,000 things is refused (`cook.preflight_limit`), and so is a model that changed since the last cook (`cook.not_cooked`), as its sockets are not known.
- **Going on ends soon,** also when a scene has thousands of others in it that are wrong: each mistake is told once, one more than 100,000 scenes in each other stops it, and only the first mistakes have a guess at the name that was meant.
- **A problem can hide another one.** Mending a blueprint's name can show that a part under it is wrong as well, which then counts as new. The caller has to send both changes in one batch.
- **Found on the way:** the line of a mistake in `overrides."room.lamp"` was that of the `[subscenes.*]` above it.

Nothing of this is in cooked files: all 55 of `sandbox_scene` were the same to the byte, so it does not raise `COOK_VERSION`. Measured beside other work, the quickest of 40 runs, for a level of 1,152 things:

| What | Before | Now |
| --- | --- | --- |
| Cook all of `sandbox_scene`, with this level in it | 26 ms | 28 ms |
| Resolve it | 7.0 to 7.6 ms | 7.9 to 9.2 ms |
| Resolve it with provenance | 7.1 to 9.7 ms | 11.4 to 12.3 ms |
| Its JSON with provenance and targets, which only tools ask for | 1.6 MB | 3.1 MB |
| Take one key out of a file of 44 KB | 1.4 ms | 3.5 ms |
| `cook.preflight` of a room that it has 36 times: nothing wrong, or 38 new problems | | 12 ms, 29 ms |

### Slice 2a

`packages/edit` has the requests and answers (`wire`, `answer`), the sizes (`mesh_bounds`) and the picking (`pick`). `geo.mesh_aabb` reads the box of a cooked mesh, `scene_physics.simple_collider` gives a collider the shape that physics gives it, and `cook.open_scene` opens a scene as its files are now, with all that is wrong and its `doc_rev`. `sausage edit` turns its flags into the JSON of a request, so there is one decoder.

What is not as in the draft, and why:

- **`Envelope` has only `op`,** and `Reply` only `ok`, `scene_ok`, `doc_rev`, `warnings`, `remaining` and `data`. What belongs to changes (`id`, `author`, `base_rev`, `target`, `dry_run`, `tx_id`, `receipt` and the rest) comes with slice 3. Until then a request that says one of them is refused instead of ignored.
- **The answers say more.** A hit has `by` (`mesh`, `collider` or `handle`), a thing found with `near` has its `distance`, `Discover` has the `scenes` and which has which in it, and `Inspect` has `place`: the `at`, `turn` and `scale` that the first of its targets would say. A refusal with `--json` is a `Reply` too, with `ok: false` and the reason first in `remaining`.
- **Only what one can touch is hit by its shape.** An area and a sensor have the 0.25 m handle, as a light does. A trigger of eight metres would be in front of all that is in it, as the marker of 16 metres was.
- **What the camera stands in counts from where the ray leaves it.** So the props in a room that is one mesh come before the room.
- **`near` without `radius` gives all things,** the nearest first. A query for a tag or a kind that nothing has says so with a warning and the nearest name, as an empty list looks like an answer.
- **SCENE may be left out** when only one scene is in no other. The last part of its name will do when no other ends so, and also the end of a PATH.
- **`doc_rev` is the same for every operation:** 16 hexadecimal digits of the scene's files, the names that `redirects.toml` changes in them, the schema, the sockets and all of its meshes. When a file was written makes no difference.
- **A model that is newer than its last cook** is one of the problems of the scene in `cook.open_scene`, and does not stop it. `sausage edit` cooks first, so there it only happens to a model that cannot be cooked.

What it does not do: a mesh is as large as its box, so a ray through an empty corner is a hit, and a room that is one mesh is in front of what is in it when the camera is outside. A thing on a joint is told at its model's origin, as there is no pose. A figure that only has a `.rig.toml` has no size.

Measured beside other work, the whole command, the middle of 40 runs each, for a level of 1,152 things out of `sandbox_scene`:

| What | Time | Answer |
| --- | --- | --- |
| `query`, the first 200 of all things | 12.6 ms | 58 KB |
| `query --near --radius` | 12.3 ms | 1.8 KB |
| `pick` | 12.4 ms | 0.1 KB |
| `inspect`, with where each value is from | 18.5 ms | 2.2 KB |
| `discover`, 26 blueprints | 13.1 ms | 8.6 KB |

### Slice 2b

`sausage edit look` leaves a request for `sausage dev`, which hands it to the runner. After a frame is drawn, the runner calls the game library's `sausage_game_edit`, saves what that drew, and gives the frame of before back to the window. The export is written by `glue.blood` when `[targets] editor` names a package. Between the two functions of that package, `edit.look_frame` does all that is the same for every game: it finds and frames the things, makes the lines and the labels, and writes the `Reply`. `packages/host` and `packages/runner` carry JSON and pixels, and depend on neither `scene` nor `edit`.

- **Both numbers stay:** `HOT_ABI` is 3 and `SAUSAGE_API_VERSION` is 36. The export is looked up like the one for requests, so a library of before loads, plays, and answers `edit.no_binding`; a test in `packages/runner` builds one. The game's own camera comes along in the JSON, so no function of the table was needed. No game has to change. One without the binding has the same generated code as before, to the letter.
- **A look waits for the newest files.** `sausage dev` keeps it back while an edit is not built, cooked or taken by the game yet. So a command that has just written a scene can look at once. When the game cannot take the edit, the picture is of the one before, with the warning `edit.old_game` and the reason; a refusal says the same. This is not yet the `ApplyReceipt` with its `doc_rev` of slice 3.
- **A look changes nothing.** The game is held for it, no tick runs, and the window and `sausage look` show what they did. A trap in the editor's code is told, and the game goes back to where it was.
- **Without `--cam`,** `--frame` stands on the side where the fewest things are in front of what it frames, from the height of a shoulder first and then from higher up. With `--cam`, it only takes the way it looks. `--frame` alone is the whole scene. A name such as `west` is the scene in the scene and not a thing `hall.west` that only ends so.
- **Labels** are what was framed first, then the nearest, then what never moves, 150 at most. One that would cover another moves a few rows, or is left out and counted. They are in the pixel letters of `packages/ui`, which has only capitals, so `Document.find` now takes a path in other capitals when only one thing has it.
- **The answer** has the camera and the size of the picture, as `pick` takes them.
- **For other commands,** such as `--look` of slice 3: `look_at(project, edit.LookSpec { frame, overlays, .. }, "after.png", seconds)` in `packages/cli/src/edit_look.blood` returns the `Reply` once the picture is there.
- **`sausage guide edit`** begins here and not in slice 5, since a game's author has to write the binding.

What it does not do: the picture is as large as the game's window. A hull or a mesh that is a collider is drawn as its box. It needs `sausage dev`, and a game that stopped at a trap cannot be looked at.

Measured beside other work: a look takes 0.12 s as a command, and one right after a scene was saved 0.17 s, with the cooking in it.

### Slice 3a

`packages/edit` works out what a change makes of the text (`ops`), what is different afterwards and how it goes back (`sheet`, `undo`), and reads the requests (`wire_change`). It touches no file. `cook.DocLock` is the lock, `cook.replace_file` gives a file its new bytes whole, and `cook.open_scene_as` shows a scene as it would be with another text. `packages/cli` has the commands (`edit_change`) and the history with its recovery (`edit_store`).

**How a change is written:** take the lock, put in order what a stopped program left, compare `base_rev`, plan, `cook.preflight`, compare the revision again. Then write the next history beside the old one, so that a full disk is seen before anything changes; write `pending.json`; replace the scene's file; replace the history; remove the record. The new text goes into a hidden file beside the scene, is synced, and takes its place only while the scene still has the bytes that the change goes by.

What is not as in the draft, and why:

- **`--look`, `--frame` and `--wait` became slice 3b,** as they need `editor.draw` and a running game that knows of the change. Without them, `applied` and `captured` in the receipt are false: nobody has asked the game.
- **An undo keeps lines and not values.** The history has each piece of text that a change replaced, with the table and the lines beside it. That brings back comments and spelling to the byte, also for a table that was removed. Lines that others wrote elsewhere stay, and a piece that is another one now is `edit.undo_conflict`, with the key.
- **`Place` has `fields`,** as a marker or a light has no blueprint, and its `at` may be left out: with `stand_on` the thing is then in the middle of the other one's top. With both, the height is from `stand_on`, and x and z are places in the scene. Without `stand_on`, `at` counts from the parent, as in a file.
- **`scale` in a `Move` is always the thing's own,** also in the space of the world, where a turned thing has none.
- **`Delete` of what comes from another scene** writes `remove = true` in the open one and takes out what that said about the things on it.
- **`Duplicate` copies what the file itself places,** else it is `edit.not_here`.
- **A whole scene inside another one** can be deleted. Moving it came with slice 4.
- **`ClearOverride` leaves an empty header** of a facet, as slice 1 decided for `patch_toml`.
- **`Reply` has `removed` too,** and leaves out what is empty. More than 200 things in `affected` or `removed` are a warning with their number, and not a list.
- **A change that would break something** is `ok: false` with all new problems in `remaining`, and not only the first.
- **Undo and redo** take a `base_rev` and do not need one: they compare the lines themselves. SCENE may be left out, as the history knows it.
- **A request with an `id` that is sent again** gets the first answer without `affected`, and the warning `edit.done_before`. The same `id` with another request is `edit.id_taken`.
- **`batch --file` takes a list of changes,** an object with `ops`, one change, or an `Envelope` as `std.json.encode` writes it. A value on the command line is TOML when it reads as one, and else a text, so `--param wood=pine` needs no quotes.
- **A file with old names of `redirects.toml`** is refused (`edit.old_names`) until `sausage cook --fix` has written the new ones.
- **Limits:** 1,000 changes and 16 MB in a request, and the last 500 changes or 4 MB in the history. An operation that goes by an earlier one of its batch needs another look at the scene, and too many of those are `edit.too_much_work`.
- **People see the `doc_rev`** in the last line of every answer, as they need it too.

**What was tried on it.** The power goes before and after every write, sync and rename of a change, and of the recovery itself, with 16 orders each in which the disk may have kept things (`std.sim.sim_fs_cut_sweep`). The program ends, or one write is refused or is only half done, at each step of the whole command, and the same request is sent again. Without the sync of the new text, the sync of the folder, or the record, that test fails. Random changes and their undo give back the first bytes, with CRLF too. `examples/sandbox_scene/tools/edit_proof.ts` does the four commands of an agent, runs eight programs at once, and kills sixty of them with SIGKILL, in half a minute.

What it does not do:

- An editor that knows no lock can still save in the moment between the last comparison and the rename.
- The file that takes the place of another one has its permissions, and belongs to whoever ran the command. A second hard link keeps the old text.
- Only Linux was run. For Windows there is a second of patience when a file is open elsewhere, and the order of steps is the same; the entry `sandbox-scene-edit` in `compat/checks.toml` has yet to run there.

Measured beside other work, the whole command, the middle of 21 runs (7 for the batch of 1,000), for `levels/house.scene.toml` with its 107 things:

| What | Time | Its undo |
| --- | --- | --- |
| `place` | 63 ms (57 and 92 ms in other runs) | 74 ms |
| the same with `--dry-run` | 15 ms | |
| `batch` with 20 placements | 60 ms | 60 ms |
| `batch` with 20 crates, each on top of the one before | 121 ms | 60 ms |
| `batch` with 1,000 placements | 186 ms | 136 ms |

Most of a small change is waiting for the disk, so that nothing is lost when the power goes.

### Slice 3b

A change with `--look` or `--wait` is written and cooked as before. Then `sausage edit` asks the running game about it, as `sausage edit look` does, and fills in the receipt.

**How `applied` is known,** in three steps, so that it is about this `doc_rev` and no other:

1. `sausage dev` holds the question back until the runner has answered for the newest files. Then it opens the scene, takes its revision, and compares the files with those it cooked once more. When somebody saved one in between, it waits for that first. It gives a revision only for a scene that was itself cooked from its newest text.
2. The runner says with its answer the number of the last `assets` command whose files the game has taken: when `on_reload` ran to its end with them, or at once when they needed none. When that is another number than at step 1, the answer has no revision.
3. `applied` is true when the revision is the one the change left, the game shows this scene, and `editor.view` tells of no problem. `captured` is true when there is a picture of that besides.

What the decision left open, and what was chosen:

- **Without a game that can show it,** a change with `--look` or `--wait` is refused before anything is written: `edit.no_binding`, `edit.no_game` (also while `sausage dev` still builds for the first time), or a folder for the picture that is not there. With `--dry-run` it is `edit.no_picture`.
- **Whatever goes wrong afterwards is a warning,** and the change stays. `ok` is true, `committed` too, and the exit code is 4. So 1 always means that nothing was changed. The warnings are `edit.superseded` with both revisions, `edit.old_game`, `edit.game_problems`, or what the look was refused with.
- **Superseded:** when another change came before the game had this one, `applied` and `captured` are false, although the game has most likely both. The picture is saved all the same, and the warning says that it is of a later state.
- **When only the picture fails,** such as with `--frame` and a thing that the game took away, the game is asked once more without one, so `applied` is still known. Not after a trap, which could come again.
- **A file elsewhere that cannot be cooked** does not matter to `applied`, but is told with `edit.old_game`.
- **`--frame affected`** leaves out what is on another framed thing. It is the whole scene when nothing is left to be framed, as after a delete, and for more than 200 things. Other paths can be named beside it.
- **`build`** is the runner's number of the instance (`Dvr.build`): another one whenever the game began anew with other files or code. `tick`, `build` and `game_problems` are what the game said when it answered, also when `applied` is false.
- **`Reply.data` is the `LookData`** of the picture, with its camera, so that `pick` can go on from it.
- **`--timeout SECONDS`** is there as for `look`. A request that is sent again with its `id`, and a change that the file has already, are asked about too.

`HOT_ABI`, `SAUSAGE_API_VERSION` and `COOK_VERSION` are as they were: only the JSON lines between `sausage dev` and its runner say more.

**What was tried on it.** In `packages/cli`, the real `sausage dev` code with a played runner: somebody saves the scene before the game has it, or between the two looks at the files; the game has files and did not begin anew; it has problems; five ways in which a look is refused; nobody answers. Without the comparison of revisions, that of the numbers, or the second look at the files, a test fails. `examples/sandbox_scene/tools/receipt_proof.ts` does the four commands of an agent on the running game, with a picture of its twenty things. It runs six programs at once, stops `sausage dev` until two changes are in the file, and gives the game a level that it refuses and one at which it traps.

What it does not do:

- `applied` is about the scene that the game shows. A change of a scene that is only inside that one is `edit.other_scene`. Made through the outer scene with `--target source`, it can be seen.
- A loose thing that play has moved stays where play has it (ADR 0081), so `applied` does not say that it is at its new place. A game that loads its level later than in `on_reload` has to say so in `problems`.

Measured beside other work, in four runs, for `levels/house.scene.toml`: `batch` with 20 placements and their picture 0.17 to 0.23 s, `move` with a picture 0.17 to 0.25 s, `undo --wait` 0.12 to 0.17 s.

### Slice 4

The parts are where the decision has them. `packages/edit` has the viewport, which knows the scene, the mouse and the handles, and is run by the game's own code. `packages/runner` holds the game and carries text to and fro, without knowing what a scene is. `packages/cli` hands over what the files say.

**A frame of it.** The runner calls the game's `sausage_game_edit` in place of `draw`, with the mouse, the keys and what came in since. It gets back what to keep for the next build, whether the mouse turns the camera, and now and then a change. For a change it starts `sausage edit batch SCENE --file viewport.json` and does not wait for it: the same lock, `base_rev`, preflight, history and recovery as for anybody else, by the author `viewport`. Nothing else writes a scene. Until the answer and the new scene are there, the viewport is `busy` and sends nothing more.

**What the files say** comes from `sausage dev`, in a file of its own for each state: `.sausage/dev/editor/doc-N-REV.json`, of which the last two stay. It has the scene with its provenance, what is wrong with it, the schema, and the parameters of the blueprints. For `levels/house.scene.toml` that is 280 KB.

What is not as in the draft, and why:

- **The runner hears of the scene by a command of its own, `doc`,** and not in `assets`. The scene is opened from its text, so there is one also when nothing had to be cooked or something could not be. The runner tells which scene it is about (the event `editing`), so nothing is opened for whoever does not edit.
- **`sausage editor --scene PATH` is refused** (`edit.other_scene`). The game says which scene it shows, and only it can go to another.
- **All of `sausage request` waits while the editor is open,** besides recordings and the timeline, with `edit.is_open`. A request may change the game, and then it would not be as it was.
- **New code runs one tick,** as every reload does. So a save of the game's code while the editor is open moves the game on by a sixtieth of a second.
- **The checkpoint is taken when the viewport begins,** also under new code. A trap in the editor's code closes it and goes back there. The sound that was silent for the editor comes back as loud as it was.
- **A stopped game goes on as soon as its files changed again,** with the editor or without it, from its last checkpoint. In the window Ctrl+Z starts `sausage edit undo --tx last`, a new name for the last change that is still there, whoever made it.
- **`move`, `set` and `delete` take a whole scene in the scene,** at any depth, as people drag rooms. `ResolvedScene.scenes` lists them with their places. The cooked file does not have that list, so `COOK_VERSION` is as it was. A scene inside a scene is moved from the open one by an override, or with `--target source` in the file that has it.
- **A pick goes by the triangles of a mesh** where the ray meets its box (`geo.mesh_hit`). Boxes alone were tried first, below.
- **Ctrl+Z in the window takes back only what was changed there,** or a change that stopped the game. What an agent or a terminal changed stays, as one key could undo it unseen. The user agreed on 2026-12-25.
- **Alt+F4 is the desktop's.** The function keys are now read where every key is, also those of a test.
- **F4 is taken as F5 to F10 are,** so a game never sees it as a key. `sausage dev` names it at its start where the game has an editor, and a game without one tells in its window what is missing. But a game can have a button on such a key, and then the key does both. That is told now (`dev.key_taken`), for F4 and for the others.
- **The arrows and Enter are a panel's** from a press on it until the next press on the scene. Pads do nothing in the viewport yet.

**Boxes or triangles.** 80 by 45 rays from several places, the nearest box against the nearest triangle:

| Scene | Another thing than the one that is seen | A thing where none is seen | Boxes, a ray | Triangles, a ray |
| --- | --- | --- | --- | --- |
| `levels/house.scene.toml`, 107 things | 3 to 7 % | 0 to 1 % | 4 to 26 µs | 26 µs at most |
| A made-up valley: a ground of 28,800 triangles, a house and an arch in one mesh each, a shelf with cups | 1 to 15 % | up to 21 % | the same | 3 ms at most |

In the house these were open doors, lamps and broken crates. In the valley nobody could have clicked through the arch. So triangles are used, but only for meshes whose box is hit, and only on a click.

**What was tried on it.** `examples/dev_proof -- --edit` plays the small game with `sausage dev --edit` and a mouse of numbers: 18 checks, from the first click to a program that ships without a word of the editor. `packages/runner` holds a game in C for the same, with refusals, a trap in each place and the sound. In `packages/edit` a hand of numbers works on a real text through `Draft`, with each frame going through its JSON, and `FlyOrbitCam.step`, `Gizmo.update` and `Gizmo.emit` allocate nothing. The sandbox was played under `sausage dev --headless --edit`, with pictures of each step. That showed two faults which no test had: the editor opened before the game's first picture and so had no camera to begin with, and after each change the dummy and the lantern of that game were missing, as only its `tick` placed them. From letting go of a handle to the new scene in the game and in the viewport took at most 0.3 s there, beside other work, read from a state file that is written four times a second.

What it does not do:

- Nobody has held a real mouse in a real window yet. `compat/checks.toml` has what to try by hand (`editor-window`).
- Only Linux was run.
- A figure with bones is taken by its dot, as the viewport does not know its pose.
- What a game draws only after a tick is missing after a change, until the game goes on. `sausage guide edit` says so.
- Ctrl+Z takes back what was changed in this window. What an agent changed is taken back by its `tx_id`, unless it stopped the game.
- While `sausage dev` builds new code it hands over no new scene. A change that is made meanwhile is in the file, and the viewport is `busy` until the build is done, for 60 seconds at most.

### Slice 5

Both panels are functions over the `Open` of slice 4: the document, the selection, and whether a change is on its way. They draw with `packages/ui`, keep what they need in `PanelsKeep`, and give back a `PanelAsk`: a selection, a look at something, or a change with its target. They write nothing. `outliner_view` and `inspector_view` are the same as JSON, for tests and tools.

**The inspector knows no facet by name.** Its rows come of four lists: `scene.facet_kinds()`, the game's `scene.Schema`, the parameters and variants of the blueprint, and what is left over in `provenance`. `facet_kinds` goes along the same `walk_` functions that read a file, so what the reader takes is also what is drawn. The facet `[nav]`, which another branch adds, was drawn with all its fields and nothing written for it here.

**A value and who says it.** `Provenance` has a new field `value_toml`: the value as a file would say it, only with `keep_provenance`, so nothing cooked is another. What no file says is shown with the word `default`. `ThingRow.chain` is every file that says something of it, the strongest last.

**Where a change goes is shown before it is made.** Over the rows are the file and how many things of the scene change with it. For a thing out of another scene one chooses between this level and its own file, and each thing that is selected anew begins with this level. When a stronger file says the value too, the row tells that nothing would change here.

What the decision left open, and what was chosen:

- **A wrong value is refused at two places.** The panel tries the value on a scene of one thing, with the reader of scenes itself, so the reason and the fix are those of `sausage edit` and nothing is sent. What only the other files can tell, such as whether a blueprint is there, is refused by whoever writes, and stands under the same row then.
- **Values are typed short:** `4`, `1 0 2.5`, `night, cover`. What is shown is never so short that it would be read back as another value; then it stays as the file has it. `sausage edit set` reads a value with the same function where it knows nothing of the field.
- **One change at a time is on its way,** since each goes by the `doc_rev` that the one before it made. What is sent meanwhile waits.
- **`x` clears by the names that the file uses,** so `tags_add` goes and `tags` of the blueprint stays. Tags that are typed are all of them, and take the place of `tags_add` and `tags_remove` in one change with it.
- **The parent is set by `Reparent`,** which leaves the thing where it is.
- **Half a text is kept by path and field,** not by row: for the last 64 of them, also when something else is selected.
- **The outliner has the whole scene in the scene as a row,** in the color of values that come of one, with its file, also when nothing is in it. A model's scene has the name of the model.
- **The inspector has its place,** `at`, `turn` and `scale`, which is all that `sausage edit move` can change of it. The rules are those of a thing: this level or its own file, who says the value, one change at a time, and a wrong value refused in its row. Its own file is the scene that put it there, so a change in it counts for each use of that scene. In a model nothing can be changed, and the rows say so. For this `ResolvedScene.scenes` tells who says each value, as `provenance` does for a thing.
- **All about whole scenes is worked out last,** once it is known that the scene is not too large. Scenes that double in each other would else be told one by one: with the first version a test of that took 52 seconds in place of 5, and now it takes 9.
- **There is one selection,** that of the viewport. A click in the picture, a row of the outliner and `P` (from a thing to the scene that it is in) all set it, and the inspector shows the last of it. It is there again after a reload, and when the editor is closed and opened.
- **The search is that of `query`:** every word has to be in the path, tags, files or kind.

**Large lists.** Only the rows in sight are declared, with eight more on both sides, and those that a key leads to from the one with the focus. For this `packages/ui` has `View.scrolled`, how far a list went in this very frame, and `View.custom_button`, a row that left and right fold. A frame of both panels that is as the one before allocates nothing with 1,000 things, and a test holds that.

**What was tried on it,** without a window: what is drawn by `dump_tree`, keys and pad through each row in both directions, clicks, typing, a reload in the middle of a text. Each value that is shown was typed as it is, in the level and at its source, and `sausage edit`'s own code made the same scene of it. The same for the 1,837 values of `levels/house.scene.toml`, once, without a refusal. Nine changes that break something, such as no check before sending or no rows beyond the window, each make a test fail. Pictures of both panels over that level, with the built-in letters and with a font, were looked at; no test keeps them.

For whole scenes each place that is shown was changed in the level and at its source, in a scene with a house that is there twice and scenes three deep. It went to the file that was told, changed as many scenes as were told, and undo gave back each byte. Five changes that break this each make a test fail. In the game of `examples/sandbox_scene` itself, under `sausage dev --headless --edit`, a script selected the alcove in the hall by its row, typed a place for this level, took it back with `Ctrl+Z`, typed a turn at its source, was refused a scale of 0, and closed and opened the editor. The files and the pictures were right each time. That script is not kept.

What it does not do:

- It shows the last of several selected things, and changes only that one.
- The search finds things, and no whole scenes.
- The parameters and variants of a blueprint that the document does not have are typed as text, and what is wrong with them is told by whoever writes.
- A text box has one line and no selection (ADR 0067), so a long list of names is easier to change in the file.

---

## Risks & Limits

- **Non-cooperating external editors:** Advisory `flock` serializes all `sausage` processes; an external save during the microsecond between recheck and rename cannot be blocked by POSIX locks alone.
- **Large scenes:** `doc-<rev>.json` with provenance and targets is ~3.1 MB at 1,150 entries (see [As built](#slice-1)); past a few thousand entries, omit bulk provenance from `doc-<rev>.json` and fetch it on demand via `Inspect`.
- **Stale schema while `sim/` fails to compile:** Matches `sausage dev` (ADR 0081 slice 4) — uses last good `.sausage/scene.schema.json` with a warning.
- **Single-line `ui.text_input`:** No text selection or copy/cut (ADR 0067); multi-line editing belongs in a text editor.
- **Unverified at design time:** Real-GPU 500-entry Outliner/Inspector cost (gated by `@budget(max_heap_allocs: 0)` in Slice 5) and Windows/macOS live runner behavior (tracked via Slice 4's `compat/checks.toml` entry).
