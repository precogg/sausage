# ADR 0115: Held World Inspection, Free Camera, and Subject Picking (`packages/inspect`)

- **Date:** 2026-12-28
- **Status:** Proposed
- **Builds on:** [ADR 0008](0008-build-run-dev.md), [ADR 0020](0020-live-timeline-and-rolling-dvr.md), [ADR 0032](0032-core-math-geometry-and-rng.md), [ADR 0074](0074-core-and-optional-modules.md), [ADR 0085](0085-state-inspector.md), [ADR 0087](0087-decision-trace.md), [ADR 0093](0093-visual-editor.md), [ADR 0107](0107-dev-deck.md)
- **Requires:** [ADR 0107](0107-dev-deck.md) Slice 4 (for Slice 4b only: F7 `note.json` free-cam metadata)
- **Amends:** [ADR 0093](0093-visual-editor.md) (`FlyOrbitCam`, `CamGrab`, `CamMove`, `CamSpec`, and fixed-direction framing move to `packages/inspect`), [ADR 0107](0107-dev-deck.md) (the deck gains a camera/follow pill, a Subject Card, structured actor decisions, and exact `State` focus while held)

## Open questions

1. **Camera pose on a fresh F8 after resuming live play:** Should each new F8 hold start seamlessly on the current live game camera (resetting detach), or reopen at the last detached free-cam pose from earlier in the session? *(Recommended: always start on the current live game camera so the picture never jumps to a stale vantage point from minutes ago, while preserving `FlyOrbitCam.speed` and keeping the previous free-cam pose reachable via a `Last cam` button / `Shift+C`.)*
2. **Games with `[targets] editor` (ADR 0093) but no `[targets] inspect`:** Should F8 automatically fall back to `editor.draw` for camera detach without subject inspection, or stay explicit and require `[targets] inspect` (with a one-line `edit.world_of(snapshot)` helper for scene-based games)? *(Recommended: stay explicit with `[targets] inspect`, plus a helper in `packages/edit`. That keeps `runner` and F8 completely independent of `packages/scene` and makes opt-in behavior predictable.)*
3. **CLI and agent inspection while held (`sausage dvr world` / `sausage dvr look --cam`):** Should Slice 4a expose the same read-only world snapshot and free-cam picture capture to CLI/agents, or keep ADR 0115 strictly interactive in the window? *(Recommended: include as Slice 4a; it reuses the exact same `sausage_game_inspect` carrier with zero extra game code and lets agents inspect the same actors and angles the player sees.)*

## Context

### What is missing in `sausage dev`

Today `sausage dev` splits spatial navigation and time travel into two mutually exclusive modes:

- **F8 Hold & Tape** ([ADR 0020](0020-live-timeline-and-rolling-dvr.md), [ADR 0107](0107-dev-deck.md), [scrub.blood](../../packages/runner/src/scrub.blood)) freezes the simulation, lets you scrub or replay the rolling DVR tick-by-tick, inspect the F10 state tree ([state_part.blood](../../packages/runner/src/state_part.blood)), and read in-force `observe.decide` records ([ADR 0087](0087-decision-trace.md), [tape_part.blood](../../packages/runner/src/tape_part.blood)). However, while `p.scrub.on` is true, [frame.blood:256,295,323](../../packages/runner/src/frame.blood#L256) stops ticking the game, discards viewport pointer/key input, and only calls `p.game.draw(w, h)` from the game's own camera. You cannot fly to another angle, click an entity in the world to ask what it is doing, or scrub the tape from a close-up vantage point.
- **F4 Visual Editor** ([ADR 0093](0093-visual-editor.md), [editing.blood](../../packages/runner/src/editing.blood)) provides `FlyOrbitCam` ([cam.blood](../../packages/edit/src/cam.blood)), CPU ray picking, and an optional glue export `sausage_game_edit` ([glue.blood:196](../../packages/cli/src/glue.blood#L196)) that invokes `editor.draw(state, show, view, cam, lines)`. However, F4 explicitly blocks F8 and tape controls ([editing.blood:178-182](../../packages/runner/src/editing.blood#L178)), mutates authored `.scene.toml` files on disk, and `packages/edit` depends on `packages/scene`, `packages/scene_physics`, `packages/geo`, and `toml` ([edit/package.blood](../../packages/edit/package.blood)). Games with procedural worlds and dynamic physics actors—or 2D worlds—do not use `.scene.toml` for runtime entities and cannot use F4 to diagnose live gameplay moments (for example, flying up behind a receiver's hands on a 4th-down drop and stepping tick-by-tick through the catch gather).

### Code-verified ground truth in this repo

- **Optional library exports without bumping `HOT_ABI`:** `HOT_ABI` is `3u32` ([hot_guest.blood:8](../../packages/core/src/hot_guest.blood#L8)). `sausage_host_open` ([image.c:330-336](../../packages/host/csrc/image.c#L330)) resolves optional exports with `symbol(lib, ...)`, so `sausage_game_edit` and `sausage_game_request` load cleanly alongside libraries that omit them. `glue_source` ([glue.blood:41-139](../../packages/cli/src/glue.blood#L41)) leaves games without optional targets byte-identical. `HotGuest.tool` ([hot_guest.blood:27-29](../../packages/core/src/hot_guest.blood#L27)) is dropped as `edit.Viewport` (`edit/carrier.blood:94`), so inspection needs its own guest cache slot (`HotGuest.inspect_tool`) to coexist with `[targets] editor`.
- **Frame submission and overlay composition:** `Memory.render_frame` ([kept.blood:864-885](../../packages/runner/src/kept.blood#L864)) refills `k.frame.*`, swaps and clears `k.extras`, and calls `present(ctx)` immediately unless `k.still` is set. `present(ctx)` ([kept.blood:597-606](../../packages/runner/src/kept.blood#L597)) supplies `k.deck` and `k.cards` overlays only when `!k.clean`. In [frame.blood:310-324](../../packages/runner/src/frame.blood#L310), `p.show(...)` runs before `p.game.draw(...)`, so drawing overlays against `k.frame.viewports` before `draw` would lag by one frame after scrubs or resizes; capturing `k.frame` under `k.still = true` before `p.show(...)` and calling `present(ctx)` once avoids that lag.
- **Pictures and `sausage look`:** `shoot` ([pictures.blood:29-57](../../packages/runner/src/pictures.blood#L29)) redraws `k.frame` directly, and `look_through_editor` ([editor.blood:23-54](../../packages/runner/src/editor.blood#L23)) demonstrates saving/restoring `k.frame` and `k.extras` under `k.still = true` so an offscreen draw never corrupts the window or plain `look`.
- **Physics mutation hazard:** `guest.Physics` ([guest/layers.blood:98-120](../../packages/guest/src/layers.blood#L98)) forwards straight to the live Jolt world ([runner/exports.blood:131-168](../../packages/runner/src/exports.blood#L131)); even read-only `state` borrows cannot stop `platform.Physics` from stepping or clearing Jolt. Inspection must therefore **never** provide `guest.Physics`. Conversely, existing game draw paths (e.g. `games/ragball/game/src/look.blood:58`, `examples/fireflies/game/src/spine.blood:126`) require `platform.Host`, so `inspect.draw` must include `platform.Host`.
- **Cursor lock and input ownership:** [frame.blood:371-374](../../packages/runner/src/frame.blood#L371) sets `window.hold_cursor(hold)` using `!p.turns_with_mouse()`. [editing.blood:148-157](../../packages/runner/src/editing.blood#L148) saves and overrides `desired` cursor mode to relative (`kind: 4u32`) while grabbing the camera and restores it on release. `DeckPart.owns_mouse` ([deck_part.blood:179](../../packages/runner/src/deck_part.blood#L179)) enforces single-owner mouse arbitration from first press to full release, using `Deck.has` ([bar.blood:192](../../packages/deck/src/bar.blood#L192)).
- **Key collision under F8:** While held (`p.scrub.on`), [controls.blood:78-81](../../packages/runner/src/controls.blood#L78) binds both `KEY_ENTER` and `LETTER_E` (`101u32`) to `p.save_part()`, whereas `FlyOrbitCam` ([hands.blood:7,29-31](../../packages/edit/src/hands.blood#L7)) uses `W A S D Q E` for 6-DoF flight while RMB is held. Gating `LETTER_E` on `!looking` prevents flying upward from exporting takes.
- **Cache, reload, and trap mechanics:** `Play.load` ([main.blood:157-164](../../packages/runner/src/main.blood#L157)) preserves `p.scrub.on` and re-seeks `p.scrub.at`, but [frame.blood:71,90](../../packages/runner/src/frame.blood#L71) queues `wanted = .Some(.Looping)` when `p.tape.mode == .Looping`, which calls `go_on` and exits hold. `Play` has no `build` field; `p.dvr.build` is bumped by `took_over` ([main.blood:307](../../packages/runner/src/main.blood#L307)) and `start_again` ([main.blood:216](../../packages/runner/src/main.blood#L216)), including during trap recovery itself. Held requests can mutate state and stand still again at the same tick and instance, bumping `p.dvr.turns` ([request.blood:155-163](../../packages/runner/src/request.blood#L155), [dvr.blood:171](../../packages/runner/src/dvr.blood#L171), `past_of` at [state_part.blood:180](../../packages/runner/src/state_part.blood#L180)).
- **Multi-viewport, 2D transforms, and geometry:** Later panes in `platform.Viewport` cover earlier panes ([types.blood:139-145](../../packages/platform/src/types.blood#L139)). `platform.DebugLine` derives only `Copy` ([types.blood:329-343](../../packages/platform/src/types.blood#L329)). `ui.screen_to_world_ray` / `ui.project_world` ([project.blood:14-36](../../packages/ui/src/project.blood#L14)) match renderer projection; `core.Ray`, `core.Aabb.intersect_ray`, `core.Sphere.intersect_ray` ([geometry.blood:6-96](../../packages/core/src/geometry.blood#L6)), and `core.Transform2D.inverse` ([transform2d.blood:3-12,50-57](../../packages/core/src/transform2d.blood#L3)) already exist in Ring 0.
- **Decisions, State tree, and Ship guard:** `observe.decide` tracks one in-force decision per `(actor, part)` ([ADR 0087:28-31](0087-decision-trace.md)); `tape_part.blood:89-104` currently flattens at most 16 records into plain strings. `StateLook.set_find` ([state_part.blood:110](../../packages/runner/src/state_part.blood#L110)) runs free-text matching across paths (`observe/src/state_tree.blood:32-36,187-200`), whereas `StateQuery.path` navigates an exact canonical path. `dev_in_ship` ([build.blood:89-99](../../packages/cli/src/build.blood#L89), called at `build.blood:149,436`) blocks dev packages, `dev/`, `editor/`, and `[targets] editor`, and `reloaded_targets` ([glue.blood:10-23](../../packages/cli/src/glue.blood#L10)) feeds `caps: []` and FFI checks ([reload.blood:17-31](../../packages/cli/src/reload.blood#L17)).

### What other engines do

- **Unreal Engine** separates [Eject (`F8`) during Play In Editor](https://dev.epicgames.com/documentation/en-us/unreal-engine/in-editor-testing-play-and-simulate-in-unreal-engine) (detaching the viewport into a free-roam spectator camera to inspect actors), the extensible [Gameplay Debugger](https://dev.epicgames.com/documentation/en-us/unreal-engine/using-the-gameplay-debugger-in-unreal-engine) (game-defined per-actor diagnostic categories drawn over the viewport), the [Rewind Debugger](https://dev.epicgames.com/documentation/en-us/unreal-engine/animation-rewind-debugger-in-unreal-engine) (recording and scrubbing animation/state timelines), and the [Visual Logger](https://dev.epicgames.com/documentation/en-us/unreal-engine/visual-logger-in-unreal-engine) (per-frame actor logs + 3D shapes). *Adopted:* game-extensible per-subject fields and 3D overlays tied to a clicked actor, paired with timeline scrubbing from an arbitrary camera. *Rejected:* requiring separate opt-in recording sessions or four separate editor windows.
- **Godot 4.4+** adds [Game View Camera Override and Runtime Selection](https://docs.godotengine.org/en/stable/tutorials/editor/game_embedding.html) directly inside the embedded Game tab (separate 2D pan/zoom and 3D RMB+WASD modes, snapping back to the game camera when toggled off without losing the manual camera pose). *Adopted:* explicit 2D vs 3D world modes, in-window free-cam without a second viewport, and preserving the free camera pose on toggle. *Rejected:* embedding the game inside an editor window (already rejected in [ADR 0107](0107-dev-deck.md)).
- **Unity** uses [Scene View Navigation](https://docs.unity3d.com/Manual/SceneViewNavigation.html) beside a paused Game view. Practitioner reports consistently flag four sharp edges: cursor-lock conflicts when pausing/unpausing, double-rendering overhead from rendering both Scene and Game views, losing track of fast-moving objects when stepping frames without a persistent follow toggle, and accidentally mutating paused Play Mode state expecting edits to persist. *Adopted:* single-viewport replacement when detached (no double render), explicit read-only contract (zero risk of lost edits), one-key `Follow` across tick scrubs, and single-owner runner cursor-lock arbitration.
- **Tomorrow Corporation** ([custom tools tech demo](https://tomorrowcorporation.com/posts/how-we-make-games-at-tomorrow-corp-our-custom-tools-tech-demo)) pairs always-on rewind scrubbing with live visual inspection directly in the game viewport. *Adopted:* inspecting any tick in the rolling DVR without pre-arming a separate recorder.
- **Thin evidence:** No empirical study quantifies how often developers combine free-cam inspection with DVR scrubbing across genres. The design rests on documented engine mechanisms, practitioner complaints, and Sausage's concrete needs in procedural 3D and 2D games.

## Decision

Add **Held World Inspection** to `sausage dev`: when the game is held (`F8`), any game that opts in via `[targets] inspect` exposes its own definition of the "world"—pickable subjects (3D or 2D), game-defined diagnostic fields and 3D/2D overlays, links to `observe.decide` and F10 State paths, and a read-only camera-overridden draw function. The runner lets you seamlessly detach into a free camera, click subjects, follow them as you scrub or replay the DVR tape, and snap back to the game camera—all without touching `.scene.toml`, mutating `GameState` or Jolt physics, or shipping a single byte in `app/`.

### 1. Rings, Module Tiers, Reload Tiers, and Ship Isolation

| Package / Target | Ring | Module Tier (ADR 0074) | Reload Tier (`ARCHITECTURE.md`) | Owns |
| --- | --- | --- | --- | --- |
| `packages/inspect` *(new)* | Ring 1 | Dev (`caps: []`, zero FFI; deps: `core`, `platform`, `ui`) | Reloadable when linked into `sausage_glue`; outside ladder in `runner` | Game-facing inspection types (`WorldInspect`, `Subject`, `Bounds`, `Field`, `Line`, `Line2D`, `InspectPane`, `InspectView`), shared `FlyOrbitCam` + `CamSpec` + `CamGrab` + `CamMove` + `Cam2D` + `CamHands` + fixed-direction `fit_aabb`, CPU `pick_subject` (3D ray + 2D inverse-transform), follow math, default highlight lines, caps & UTF-8-safe sanitization, and guest `InspectCache` carrier. |
| `packages/edit` | Ring 1 | Dev (`caps: []`, zero FFI) | Reloadable in `sausage_glue` | Depends strictly `edit → inspect`. Reuses `inspect.FlyOrbitCam`, `CamSpec`, `CamGrab`, `CamMove`, and `fit_aabb` (preserving `ViewportKeep` JSON field names); keeps scene `Volume` occlusion framing, `LeftOn`/panel nav, and gizmo actions; optional `edit.world_of(SceneSnapshot)` helper. |
| `packages/deck` | Ring 1 | Dev (`caps: []`, zero FFI) | Outside ladder (lives in `runner`) | `SubjectCard` (included in `Deck.has`), bar camera/follow pill (`Game cam` / `Free cam` / `Follow`), structured actor-aware `Tape` decision rows & actor tick marks, idempotent `OpenState(path)` action, 2D subject highlights & hover tooltip. |
| `packages/host` + `packages/runner` | Ring 2 | Dev (`allow_ffi` in `host`) | Outside ladder | Optional `sausage_game_inspect` symbol lookup (`HOT_ABI` stays `3u32`), `InspectPart` state & `code_epoch` (survives reloads), single-present `k.still` frame capture & `k.inspect_lines` overlay join, clean on-demand `look` redraw while detached, multi-viewport picking, Follow-on-scrub, single cursor-release path, trap recovery, `state.json` `inspect` view. Zero dependency on `scene`/`edit`. |
| `packages/cli` | Ring 1 | Dev | Outside ladder | `[targets] inspect` in `project.blood` (`check_tables` + validation), `reloaded_targets` + optional `sausage_game_inspect` export in `glue.blood`, `dev_in_ship` guard (`inspect`, `inspector/`, `[targets] inspect`), `sausage guide inspect`, and (Slice 4a) `sausage dvr world` / `sausage dvr look --cam`. |
| Consumer `inspector/` package | Ring 1 | Dev (`caps: []`, zero FFI) | Reloadable in `sausage_glue` | Two concrete functions (`world` and `draw`) defining what this game's world is. Never linked into `app/`. |

**Ship isolation and naming:** To avoid colliding with the engine package `packages/inspect`, the conventional consumer directory is `inspector/` (mirroring `packages/edit` ↔ `editor/`). `parse_project` ([project.blood:79,126](../../packages/cli/src/project.blood#L79)) accepts `targets.inspect` and refuses `targets.ship`, `targets.game`, or any engine package name (including `"inspect"`). `reloaded_targets` ([glue.blood:10-23](../../packages/cli/src/glue.blood#L10)) includes `p.inspect` so existing `caps: []` and FFI checks ([reload.blood:17-31](../../packages/cli/src/reload.blood#L17)) enforce Ring 1 rules on the consumer package. `dev_in_ship` ([build.blood:89-99](../../packages/cli/src/build.blood#L89), updated at both call sites `build.blood:149,436`) adds `"inspect"` to `engine_dev` and blocks `inspector/` and `[targets] inspect`. `AGENTS.md:10` adds `packages/inspect` to Ring 1 Dev.

### 2. Game-Configurable World Contract

Games opt in via `sausage.toml`:

```toml
[targets]
inspect = "my_inspector"   # dev-only package (e.g. under inspector/ or dev/inspector/); never ships in app/
```

That package exports two concrete functions (matching ADR 0093's closure-free pattern; `show` parameters are omitted automatically by `glue.blood` when `[targets] show` is empty):

```blood
namespace my_inspector

/// Describe the inspectable world at the current tick for window rect `view`.
/// Strictly read-only: receives no `mut` state/show, no Render, and no Physics.
/// `selected` is the currently selected subject's stable id (or ""), so detailed
/// `fields` and overlays need only be populated for the selected subject.
pub fn world(s: State, show: Show, view: core.Rect, selected: str) -> inspect.WorldInspect

/// Draw the world from `view.cam` (or `view.view2d` for 2D worlds) plus `lines`.
/// Read-only on state; `mut show` is permitted for staging/scratch caches only, as in `game.draw`.
/// Must submit one frame via `Render.render_frame` and must not mutate persistent GPU resources.
pub fn draw(s: State, mut show: Show, view: inspect.InspectView, lines: [platform.DebugLine])
    needs { platform.Render, platform.Assets, platform.Host }
```

Core types in `packages/inspect` (all `@derive(std.Json)`, zero FFI, zero changes to `platform.DebugLine`):

```blood
namespace inspect

/// How this game's world is navigated right now. Return `.Locked` on menus/loading screens.
@derive(Copy, Eq, std.Json)
pub enum WorldKind { Locked, ThreeD, TwoD }

/// Pick volume in world coordinates (3D metres or 2D world units).
@derive(Copy, Eq, std.Json)
pub enum Bounds {
    Sphere   { center: core.V3 = core.V3 {}, radius: f32 = 0.5f32 }
    Capsule  { a: core.V3 = core.V3 {}, b: core.V3 = core.V3 {}, radius: f32 = 0.35f32 }
    Aabb     { box: core.Aabb = core.Aabb {} }
    /// Screen-sized 3D handle (0.25 m fallback), ignored behind near plane or containing ray origin.
    Point    { at: core.V3 = core.V3 {} }
    /// 2D world-space bounds (used when pane/world kind is `.TwoD`).
    Rect2D   { rect: core.Rect = core.Rect {} }
    Circle2D { center: core.V2 = core.V2 {}, radius: f32 = 16.0f32 }
}

@derive(Copy, Eq, std.Json)
pub struct Line { pub a: core.V3 = core.V3 {}, pub b: core.V3 = core.V3 {}, pub color: core.Color = core.Color {} }

@derive(Copy, Eq, std.Json)
pub struct Line2D { pub a: core.V2 = core.V2 {}, pub b: core.V2 = core.V2 {}, pub color: core.Color = core.Color {} }

@derive(Copy, Eq, std.Json)
pub enum FieldTone { Normal, Dim, Accent, Warn, Bad }

@derive(Eq, std.Json)
pub struct Field { pub key: str = "", pub value: str = "", pub tone: FieldTone = .Normal }

@derive(Eq, std.Json)
pub struct Subject {
    /// Required unique non-empty id stable across ticks (e.g. "athlete:14", "ball"). Empty or duplicate IDs are skipped.
    pub id: str = ""
    pub label: str = ""
    pub group: str = ""
    pub color: core.Color = core.Color { r: 0.94f32, g: 0.71f32, b: 0.16f32, a: 1.0f32 }
    /// World point to frame, orbit, and track in Follow mode (for 2D, z = 0).
    pub anchor: core.V3 = core.V3 {}
    pub bounds: Bounds = Bounds.Point {}
    /// Optional link to `observe.decide` / timeline records (ADR 0087).
    pub actor: Option<u32> = .None
    /// Optional canonical path in `GameState` for exact jump into F10 State (ADR 0085), e.g. "game.field.who[5]".
    pub state_path: str = ""
    pub summary: str = ""
    /// Detailed readout. Kept only for `id == selected`; unselected fields are stripped and counted.
    pub fields: Vec<Field> = []
}

/// Attached pane projection. Optional for `.ThreeD` (defaults to `Kept.frame.viewports`); required for attached `.TwoD` picking.
@derive(Copy, Eq, std.Json)
pub struct InspectPane {
    pub rect: core.Rect = core.Rect {}
    pub kind: WorldKind = .ThreeD
    pub cam: platform.Camera = platform.Camera {}
    /// World-to-window-pixel affine transform for `.TwoD` panes (reuses `core.Transform2D`).
    pub world_to_px: core.Transform2D = core.Transform2D.identity()
}

/// 2D detached camera: `zoom` is window pixels per world unit, clamped [0.01, 10000.0].
/// World -> pixel: px.x = rect.x + rect.w*0.5 + (p.x - center.x)*zoom
///                 px.y = rect.y + rect.h*0.5 + (if y_up { -(p.y - center.y) } else { p.y - center.y })*zoom
@derive(Copy, Eq, std.Json)
pub struct View2D { pub center: core.V2 = core.V2 {}, pub zoom: f32 = 1.0f32, pub y_up: bool = false }

@derive(Copy, Eq, std.Json)
pub struct Truncated { pub subjects: u32 = 0u32, pub fields: u32 = 0u32, pub lines: u32 = 0u32, pub skipped_invalid: u32 = 0u32, pub byte_capped: bool = false }

@derive(std.Json)
pub struct WorldInspect {
    pub kind: WorldKind = .Locked
    pub default_cam: Option<platform.Camera> = .None
    pub default_2d: View2D = View2D {}
    pub panes: Vec<InspectPane> = []
    pub banner: str = ""
    pub subjects: Vec<Subject> = []
    pub lines: Vec<Line> = []
    pub lines_2d: Vec<Line2D> = []
    pub truncated: Truncated = Truncated {}
}

@derive(Copy, Eq, std.Json)
pub struct InspectView {
    pub rect: core.Rect = core.Rect {}
    pub kind: WorldKind = .ThreeD
    pub cam: platform.Camera = platform.Camera {}
    pub view2d: View2D = View2D {}
    pub detached: bool = false
}
```

**Guest carrier (`sausage_game_inspect`) & zero-physics isolation:**
Generated in `glue.blood` only when `[targets] inspect` is set, with a dedicated `HotGuest.inspect_tool: u64 = 0u64` slot (independent of `HotGuest.tool` owned by `packages/edit`, dropped cleanly by `inspect.drop_cache` on `hot_close`).

- **No `guest.Physics` anywhere in `sausage_game_inspect`:** Inspection can never step, clear, or mutate the live Jolt world.
- **Three operations in `body` JSON:**
  1. `{"op":"world","view":Rect,"selected":"..."}` — provides only `{ guest.Host, guest.Telemetry(at) }` (no `Render`, no `Physics`, no `Assets`, no `mut h.state`). Calls `<pkg>.world(...)`, sanitizes/caps the result, converts & caches `lines` as `Vec<platform.DebugLine>` inside `h.inspect_tool` (for zero-JSON-line detached draws), and returns `WorldInspect` JSON.
  2. `{"op":"track","view":Rect,"selected":"..."}` — same restricted providers; calls `<pkg>.world(...)` during active DVR replay (`p.scrub.replays`), caches `lines` in `h.inspect_tool`, and returns a tiny `TrackReply { kind, banner, subject: Option<Subject>, lines, lines_2d, truncated }` (~1–4 KiB) without serializing all unselected subjects.
  3. `{"op":"draw","view":InspectView,"highlight":Option<Bounds>,"color":Color}` — provides `{ guest.Render, guest.Assets, guest.Host, guest.Telemetry(at) }` (no `Physics`, no `mut h.state`). Combines the cached `Vec<platform.DebugLine>` in `h.inspect_tool` with the default highlight wireframe for `highlight` and invokes `<pkg>.draw(h.state, mut p.show, view, lines)`. Idle 60 Hz orbit/fly frames serialize only ~300 bytes of `InspectView`—never 4,096 lines!

**Strict payload & sanitization caps:** `MAX_SUBJECTS = 2048`, `MAX_FIELDS = 64` (kept **only** on the selected subject; fields on unselected subjects are stripped and tallied in `truncated.fields`), `MAX_LINES = 512` (3D) and `MAX_LINES_2D = 512` (2D), `MAX_LABEL_BYTES = 128`, `MAX_SUMMARY_BYTES = 256`, `MAX_VALUE_BYTES = 256` (truncated on UTF-8 char boundaries), and a hard encoded reply cap `MAX_WORLD_BYTES = 512 * 1024` (512 KiB; if reached, trailing subjects are dropped and `truncated.byte_capped = true`). Subjects with empty or duplicate `id` or non-finite `anchor`/`bounds` are skipped and tallied in `truncated.skipped_invalid`.

### 3. Seamless F8 UX, Camera Controls, Picking, and Follow

1. **Entering F8 Hold (`p.scrub.on`) & `--dvr 0` / post-crash behavior:**
   - With retained DVR history (`p.dvr.oldest().is_some()`), F8 holds at the newest tick with `detached = false` (zero visual jump: the game's exact camera, including multi-pane split-screen, stays on screen).
   - With `--dvr 0` (no retained past), existing behavior is preserved ([controls.blood:50-54](../../packages/runner/src/controls.blood#L50)): F8 toggles the tape rather than holding, and inspection is unavailable (bar tooltip notes that DVR is off).
   - Post-crash F8 ([scrub.blood:86-102](../../packages/runner/src/scrub.blood#L86)) restores the last good tick (`scrub.head = .None`), where inspection works normally; resuming remains governed by existing crash-recovery rules.
   - When `world.kind == .Locked` (e.g. main menu), the camera pill is dimmed (`Locked`) and free-cam detach is suppressed until scrubbed to a tick with `.ThreeD` or `.TwoD`.
2. **Deterministic picking (attached and detached, 3D and 2D):**
   - **Pane order:** Overlapping panes (from `world.panes` if non-empty, else `Kept.frame.viewports` in `.ThreeD`) are tested in **reverse order** (later panes cover earlier panes, matching [types.blood:139](../../packages/platform/src/types.blood#L139)). When a 3D frame has zero viewports (e.g. a game drawing only a sky or loading state), picking returns no hit without crashing.
   - **3D ray picking:** Casts `ui.screen_to_world_ray(vp.camera, vp.rect.w, vp.rect.h, mx - vp.rect.x, my - vp.rect.y)`, clips hits to `[vp.camera.near, vp.camera.far]` (matching `edit/pick.blood:62-68`), skips `Bounds.Point` behind `near` or containing ray origin, and breaks exact `t` ties by `Subject` index.
   - **2D picking:** Attached `.TwoD` uses `pane.world_to_px.inverse()` ([transform2d.blood:50-57](../../packages/core/src/transform2d.blood#L50)) inside `pane.rect`; detached `.TwoD` inverts `View2D`. Tests `Rect2D` and `Circle2D`, preferring topmost / closest-center with `Subject` index tie-break.
   - **Click cycling:** Repeated LMB clicks within 4 px cycle through overlapping hits nearest-first ([held.blood:13,326](../../packages/edit/src/held.blood#L13)).
3. **Seamless detach into Free Camera & honest exceptions:**
   - First **RMB drag**, **MMB drag**, **Shift+MMB drag**, **wheel** over the viewport, or clicking **`Free cam`** seeds `FlyOrbitCam.of(vp.camera)` (for `.ThreeD`) or `View2D` from `pane.world_to_px` (for `.TwoD`) using the topmost pane under the mouse (falling back to the last pane, then `default_cam` / `default_2d`), sets `detached = true`, and draws full-window via `<pkg>.draw`.
   - **Known detach exceptions:** `FlyOrbitCam.of` ([cam.blood:64-71](../../packages/edit/src/cam.blood#L64)) clamps pitch to `±89°` and `reach` to `[0.2, 5000]`; camera roll is preserved on the initial detached pose until the first manual look/orbit turn (which levels roll to 0); a split-screen pane expands to full window aspect when detached.
   - **3D controls** (identical to F4 via shared `inspect.FlyOrbitCam`): `RMB` look + `W A S D Q E` fly + `Shift` 4× boost + wheel fly-speed; `MMB` orbit around `cam.target()`; `Shift + MMB` pan; wheel zoom.
   - **2D controls** (`inspect.Cam2D`): `RMB` or `MMB` drag pans; `W A S D` pans (`Shift` 4× boost); wheel zooms keeping the world point under the cursor fixed.
   - **`C`** (or bar pill) toggles between `detached = false` (Game cam) and `detached = true` (Free cam) while preserving the free camera pose during the same hold. **`Shift+C`** (or `Last cam` button) restores the prior hold's free-cam pose.
4. **Scrubbing from your vantage point & `Follow` (`F`):**
   - All F8 tape controls (`Left`/`Right`, `Shift+Left`/`Right`, `Home`/`End`, drag tape, `Space` replay, `L` loop, `[`, `]`, `-`, `=`, `Enter`) work continuously while `detached == true`.
   - **`F`** (or `Follow` button): if unselected, no-op; if selected and not following, detaches (if needed), frames `subject.anchor`, and enables **Follow**. While **Follow** is active:
     - Whenever `selected` is present at the new tick, camera translates by `new_anchor - prev_anchor`, updating `prev_anchor = new_anchor`.
     - If `selected` is absent at a scrubbed tick, the camera stays put, `prev_anchor` retains its last known value (preventing a jump when scrubbing back into range), and the card shows `Not present at tick T`.
     - Changing `selected` rebases `prev_anchor` immediately to the new subject's anchor.
     - `MMB` orbit and wheel zoom keep Follow active around the moving anchor; `RMB` look rotates around the eye while keeping Follow translation active; `WASD` fly or `Shift+MMB` pan unlock Follow while preserving the current vantage point.
5. **Single Input Owner, Key Precedence, and Exit Cleanup (amending [ADR 0107 §4](0107-dev-deck.md)):**
   - **Pointer ownership:** `Deck.has(x, y)` ([bar.blood:192](../../packages/deck/src/bar.blood#L192)) includes `SubjectCard.area`. `DeckPart.owns_mouse` ([deck_part.blood:179](../../packages/runner/src/deck_part.blood#L179)) keeps first-button ownership across bar, tape, state tree, and Subject Card so drags never leak into or out of the viewport.
   - **Cursor grab & unified release:** `InspectPart` uses the same saved-cursor override slot pattern as F4 (`editing.blood:148-157`), coordinated through one `Play.release_inspect_grab()` helper that clears `CamHands.held` scancodes, sets `grab = .None`, and restores the saved cursor mode. `release_inspect_grab()` runs on **every** exit or mode switch: `F8` resume (`go_on`), `F5` branch (`branch_from`), `F4` open, `C` (Game cam), CLI `dvr resume`/`branch`, typing start (`talk.typing || state.typing`), window focus loss, `WorldKind.Locked`, and trap. `Play.turns_with_mouse()` is true iff `editing` or `inspect` holds an active grab.
   - **Key precedence while held:**
     1. Open `ask` owns F5/F6/F7 ([ask.blood:97-101](../../packages/runner/src/ask.blood#L97)); open `F4` suspends F8 inspection ([ADR 0107 §4](0107-dev-deck.md)).
     2. Deck text focus (`talk.typing || state.typing`) consumes all typing keys and cancels any active camera grab; inspection shortcuts (`F`, `C`, `Esc`, `WASDQE`) are suppressed.
     3. While `grab == .Look` (RMB held in 3D), `W A S D Q E` belong exclusively to flight (`LETTER_E` does **not** call `p.save_part()`, fixing [controls.blood:78-81](../../packages/runner/src/controls.blood#L78)); `Shift` accelerates flight *and* `Shift+Left/Right` still steps 60 ticks cleanly. `Enter` always saves a take; `E` still saves when `grab != .Look`.
     4. **`Esc`** (when no text field has focus): clears `selected` (and Follow) if a subject is selected; else snaps `detached = false` (Game cam) if detached; else no-op (never resumes play).
     5. **`Show me` (`F3`) and `say` marks:** Clicking `Show me` or pressing `F3` sets `detached = false` so screen-space agent marks ([talk_part.blood:326-331](../../packages/runner/src/talk_part.blood#L326)) align with the game camera. While `detached == true`, screen-space `say` marks are hidden and the bar notes `Marks hidden in Free cam (C)`.

### 4. Subject Card, Structured Decisions, and Exact F10 State Focus

When a subject is selected while held, `packages/deck` draws a compact **Subject Card** (square corners, neutral grey `#2b2c2a`, Barlow Semi Condensed + OpenMono, [ADR 0107 §3](0107-dev-deck.md)) in the upper-right above the deck (collapsing smoothly in narrow windows):

- **Header:** color swatch, `subject.label`, `subject.group` badge, close (`×`) button.
- **Summary & truncation note:** `subject.summary`, plus a dim badge if `truncated` is non-zero.
- **Actions row:** `Follow (F)`, `Frame`, `Free/Game cam (C)`, and—when `!subject.state_path.is_empty()`—`State (F10)`.
- **Exact F10 State jump (`Play.open_state_at(path)`):** Unlike manual F10 (`toggle_state`, [deck_part.blood:93](../../packages/runner/src/deck_part.blood#L93)) or free-text `set_find` ([state_part.blood:110](../../packages/runner/src/state_part.blood#L110)), `open_state_at` is **idempotent** (opens State if closed, never closes it if open) and focuses the canonical segment-bounded path via `observe`'s `StateQuery.path` (so `player` never matches `player_backup` and aliases normalize cleanly). If the path is absent at the current tick (e.g. scrubbed before a vector grew), the panel shows `"Path not present at tick T"`.
- **Multi-part decisions (`observe.decide`, ADR 0087):** `runner/src/tape_part.blood` retains structured `ChosenRow { actor: u32, part: str, tick: u64, text: str }` before truncating the tape column to 16 rows. The Subject Card reads **all** in-force `(actor == id, part)` rows directly from `told.in_force(tick)` (never hidden behind the 16-row tape cap!), displaying one row per independent `part` with tick age. In the Tape, rows matching `selected.actor` are highlighted and per-actor event tick ticks are cached from `told.events` (respecting `told.events.lost` and invalidating on selection change).
- **Fields list:** scrollable key/value rows from `subject.fields` colored by `FieldTone`.
- **2D overlays & hover tooltip:** Hovering an unselected subject shows a compact tooltip (`label — summary`). In `.TwoD`, selection outlines (`Rect2D`/`Circle2D`) and `world.lines_2d` render in the deck's `ui.DrawList` using the exact active pane / `View2D` projection.

### 5. Exact Frame Order, Cache Invalidation, Clean `look`, Trap Recovery, and Reload Survival

In [frame.blood](../../packages/runner/src/frame.blood), the runner executes one deterministic path per frame:

1. **Mouse & key arbitration:** `p.take_mouse(...)` lets the Deck (including `SubjectCard.area`) claim pointer events first. Remaining viewport pointer/keys update `InspectPart` when `p.scrub.on && !p.editing.on && !p.game.is_halted() && p.inspect_active()`.
2. **Controls & DVR scrub/replay:** `p.controls(...)` (with `LETTER_E` gated on `!looking`) and `p.replay(x.ticks)` run inside the frame `try` block ([frame.blood:286](../../packages/runner/src/frame.blood#L286)). **Re-check the hold gate immediately after `p.controls`**—if F8 resumed or F5 branched, call `release_inspect_grab()` and take the ordinary live path.
3. **World/track refresh & cache key:**
   - Full cache key: `WorldKey { past: past_of(p), tick: p.scrub.at, assets: p.taken, selected: selected_id, view_w, view_h, detached }` — covering DVR edits (`turns` via `Dvr.note`, [dvr.blood:171](../../packages/runner/src/dvr.blood#L171)), asset swaps (`p.taken`), resizes, and mode transitions.
   - **During active DVR replay (`p.scrub.replays == true`):**
     - If `selected_id` is empty and `!follow`: skip `"world"` during playback frames and set `bounds_stale = true`.
     - If `selected_id` is non-empty or `follow`: call lightweight `op: "track"` once per displayed replay tick so Follow and the Subject Card stay live without serializing unselected subjects; set `bounds_stale = true` for unselected bounds.
   - **Before any hover/pick when `bounds_stale == true`, or whenever `WorldKey` changed while paused:** call full `op: "world"`, clearing `bounds_stale = false`. Picking therefore **never** tests stale bounds.
4. **Attached (`!detached`) single-present composition:**
   - Capture the game's frame for THIS tick under `k.still = true`: call `p.game.draw(w, h)` so `Memory.render_frame` fills `k.frame` (with THIS tick's true `k.frame.viewports`) without presenting yet, then reset `k.still = false`.
   - Populate `k.inspect_lines` (default 3D highlight wireframe + `world.lines` for `.ThreeD`; never written into `k.frame.lines`!).
   - Call `p.show(...)` (Deck + Subject Card + hover tooltip + `.TwoD` highlights using THIS tick's viewports/panes).
   - Call `present(ctx)` **once**; `present` joins `k.frame.lines` + `k.inspect_lines` into a scratch buffer only when `!k.clean`.
5. **Detached (`detached == true && world.kind != .Locked`) single-present composition:**
   - Call `p.show(...)` (Deck + Subject Card + hover tooltip + `.TwoD` highlights).
   - Call `sausage_game_inspect` (`op: "draw"`) with `InspectView`, `highlight`, and `color` (reusing cached lines in `HotGuest.inspect_tool`; `k.inspect_lines` stays empty). `Memory.render_frame` presents once with `k.deck` on top.
6. **Clean on-demand `sausage look`, `edit look`, and z-fight scans while detached:**
   - Plain `look` (without `--window`), `edit look`, and `fights` save `k.frame`, `k.extras`, `k.presented`, and `k.inspect_lines`, set `k.still = true` and `k.clean = true`, clear `k.inspect_lines`, run `p.game.draw(w, h)` to capture the clean game-camera frame of `p.scrub.at`, capture the picture via `shoot`, and restore the detached display frame (following [editor.blood:23-54](../../packages/runner/src/editor.blood#L23)).
   - `look --window` captures the detached window + deck as currently displayed.
7. **Trap recovery & dedicated `code_epoch`:**
   - `Play` keeps `code_epoch: u64`, incremented **only** on `report.ok` inside `Play.load` ([main.blood:157](../../packages/runner/src/main.blood#L157))—never by `took_over` or `start_again`.
   - Before invoking `sausage_game_inspect`, ensure a `Keyframe` of the displayed moment is available. On a trap in either `"world"`, `"track"`, or `"draw"`:
     1. Latch `inspect.failed_epoch = Some(p.code_epoch)` (disabling all inspection ops until a new build succeeds or the user clicks `Retry`).
     2. Call `release_inspect_grab()`, set `detached = false`, clear `k.inspect_lines`, `k.extras`, and `k.still = false`.
     3. Restore the displayed tick via tracked `Play.enter(.Back(saved_key))` (or `go_back(mut p, p.scrub.at)` if needed), followed immediately by **`hush(p)`** ([scrub.blood:118-119](../../packages/runner/src/scrub.blood#L118)).
     4. Surface the error via `p.notice(...)` ([editing.blood:160](../../packages/runner/src/editing.blood#L160)) and emit `diagnostic` with `of: "inspect"`, then draw the game camera in the same frame. If recovery itself traps, fall through cleanly to the existing halted-game path. *(Note: recovering a halted instance runs `on_reload` per ADR 0071, which matches F4's existing recovery boundary.)*
8. **Hot-reload survival (including during a recorded loop):**
   - `InspectPart` (camera pose, `detached`, `selected_id`, `follow`, `speed`, `last_cam`) lives in `packages/runner`, so it survives hot-reloads cleanly.
   - While `p.scrub.on` is true, a successful `reload` or `assets` change in [frame.blood:71,90](../../packages/runner/src/frame.blood#L71) **defers** automatic `wanted = .Some(.Looping)` restart until the user resumes (`go_on`) or starts playback, keeping you at `p.scrub.at` with your vantage point intact. If the new build drops `[targets] inspect` or changes `WorldKind` to `.Locked`/`.TwoD`, `InspectPart` resets/adapts gracefully without trapping.

### 6. Observability & Hard-Invariant Compliance

- **Game-agnostic:** `packages/inspect` knows only coordinates, bounds, labels, key/value fields, actor IDs, and state paths—zero game-specific concepts.
- **Rings:** `packages/inspect` is Ring 1 Dev (`caps: []`, zero FFI); only `packages/host` touches `dlsym`/`GetProcAddress`; `sausage_game_inspect` never provides `guest.Physics`.
- **Zero-allocation math + measured carrier budgets:** Zero work while playing live; `FlyOrbitCam.step`, `Cam2D.step`, `pick_subject`, and steady Subject Card redraws are guarded with `@budget(max_heap_allocs: 0)`. The full JSON `world`/`track`/`draw` paths are benchmarked separately on small (2-subject) and large (500-subject) fixtures.
- **Dual parity & Postel's Law:** Every wire type derives `std.Json`; malformed JSON or unknown `op` returns structured `core.Diagnostic`; non-finite floats, duplicate/empty IDs, and oversized payloads are sanitized and reported via `Truncated`.
- **Observability:** `state.json` exposes an `inspect` block (`available`, `failed`, `detached`, `kind`, `cam`, `view2d`, `selected`, `follow`, `subjects`, `truncated`, `world_us`).

## Rollout

| Slice | Scope / files | Needs | Acceptance proof | State |
| --- | --- | --- | --- | --- |
| 1 | `packages/inspect` (types, `Line`/`Line2D`, `Truncated`, 512 KiB & UTF-8 caps, shared `FlyOrbitCam` + `CamSpec` + `CamGrab` + `CamMove` + `Cam2D` + `CamHands` + `fit_aabb`, CPU 3D/2D `pick_subject` with reverse-pane order, near/far clipping, and click-cycling, Follow math, `InspectCache` guest carrier); migrate `packages/edit` (`cam.blood`, `hands.blood`, `framing.blood`, `package.blood`) to `edit → inspect`; `packages/core/src/hot_guest.blood` (`inspect_tool`); `packages/cli` (`project.blood:79,126`, `glue.blood:10-23` + `sausage_game_inspect`, `build.blood:89,149,436` `dev_in_ship`); `AGENTS.md:10` | — | Unit tests for sphere/capsule/AABB/point/Rect2D/Circle2D picking, reverse-pane order, near/far clipping, overlapping click-cycling, duplicate/empty ID + NaN + 512 KiB byte-cap + UTF-8 truncation, Follow anchor persistence across absent ticks; `@budget(max_heap_allocs: 0)` on `FlyOrbitCam.step`, `Cam2D.step`, and `pick_subject` over 1,000 subjects; carrier compile + JSON round-trip test with nonempty 3D/2D lines both with and without `Show`; `edit` `ViewportKeep` JSON parity + F4 camera tests pass; `glue` test verifies byte-identical output without `[targets] inspect` and `reloaded_targets` caps/FFI check on consumer inspector; `sausage check` tests both `dev_in_ship` call sites (`build.blood:149,436`) rejecting `packages/inspect`, `inspector/`, and `[targets] inspect`, plus combined `[targets] editor` + `[targets] inspect`. | planned |
| 2 | `packages/host` (`image.c:330-336`, `raw.blood`, `session.blood` optional `sausage_game_inspect`); `packages/runner` (`inspect_part.blood`, `frame.blood`, `controls.blood`, `kept.blood`, `pictures.blood`, `main.blood`, `scrub.blood`, `state.json` `inspect` view): single-present `k.still` attached highlights (`k.inspect_lines`), seamless 3D + 2D detach, split-screen & resized/letterboxed 2D picking, Follow across `scrub_to`/`replay`/`loop`, `op: "track"` replay refresh + stale-bounds refresh-before-pick, `LETTER_E` flight guard, unified `release_inspect_grab` on all exits, clean on-demand `look` while detached, `code_epoch` trap recovery + `hush`, deferred loop restart on held reload, `say` mark hiding & F3 snap-back | 1 | Runner tests: F8 starts on Game Cam; LMB picks in pane 1 of 2-pane split-screen and in a resized/letterboxed 2D game; RMB+W/E flies without calling `save_part`; RMB+F5/F8/F4/CLI-resume/focus-loss/typing release cursor & scancodes; `C`/`Esc` transitions; scrubbing updates Follow delta and preserves selection across held `sausage request` (`turns`) edits; plain `look` vs `look --window` at same scrubbed tick produce game cam vs detached cam; repeated inspection + forward stepping + F5 branch match uninspected control state & physics hashes identically; trap in `"world"` or `"draw"` recovers cleanly to `p.scrub.at`, stays hushed, latches `failed_epoch` on idle frames, and recovers on new `Play.load`; recovery-trap falls through to halted; held reload during `.Looping` stays held at `p.scrub.at`; `--dvr 0` and post-crash F8 behave as specified; missing symbol / matching-engine guest without binding loads cleanly; measured orbit & replay frame times on 2-subject and 500-subject fixtures. | planned |
| 3 | `packages/deck` (`subject_card.blood`, `bar.blood` camera/follow pill & `Deck.has`, `tape.blood` structured actor rows & actor tick marks, 2D highlights & tooltip); `packages/runner` (`tape_part.blood` pre-truncation structured `ChosenRow`, `state_part.blood` idempotent `open_state_at` via `StateQuery.path`); `packages/cli` (`sausage guide inspect`); `examples/dev_proof --inspect` (3D + 2D fixture) and `compat/checks.toml` entry | 2 | Deck layout/hit tests for Subject Card in narrow/wide windows, `Deck.has` blocking click-through, `@budget(max_heap_allocs: 0)` on steady redraw; `open_state_at` opens (never toggles shut) and matches exact segment-bounded path (handling absent paths cleanly); multi-part `observe.decide` test for an actor outside the top 16 tape rows; `dev_proof --inspect` proves F8 detach, pick, scrub-from-vantage, Follow, reload survival, and zero `inspect` symbols in shipped binary. | planned |
| 4a | CLI & agent inspection (`sausage dvr world [--select ID] [--json]`, `sausage dvr look --cam ...` / `--frame ID`) | 2, 3 | Headless CLI test queries `dvr world --json` while held, selects a subject, captures a free-cam PNG matching `inspect.draw`, and verifies refusals (`inspect.no_binding`, `inspect.not_held`, `inspect.locked`). | planned |
| 4b | F7 `note.json` free-cam metadata (`cam`, `view2d`, `selected`) when taking notes while detached | 2, 3, ADR 0107 Slice 4 | Note taken while detached captures the detached viewport and round-trips `{cam, selected}` in `note.json`. | planned |

## Alternatives considered

- **Reuse F4 (`packages/edit`) and allow F8 scrubbing inside F4:** Rejected. `packages/edit` is built around `.scene.toml` documents, `packages/scene`, `scene_physics`, and disk-mutating transactions. Procedural/dynamic games (sports, physics sandboxes, 2D arcade games) do not author runtime actors in `.scene.toml` and should not have to pull `scene` or fake a `ResolvedScene` just to fly around a paused frame.
- **Let `game.draw` read raw input while held so each game builds its own free camera:** Rejected. Every game would re-implement fly/orbit controls, cursor locking, deck mouse arbitration, picking, and subject cards, and games would inevitably leak camera/debug state into `GameState` or break F8 key handling.
- **GPU color-ID picking or Jolt physics raycasts for picking:** Rejected. GPU readback stalls frames and breaks headless tests; Jolt raycasts miss 2D games, non-physics entities, and composite multi-body ragdolls (where a 15-body ragdoll should pick as one logical subject, not `body_id 247`). Explicit `Bounds` in `WorldInspect` are deterministic, zero-stall, and work identically for 3D ragdolls, sprites, and abstract markers.
- **Pass `platform.Physics` into `inspect.draw` like `editor.draw`:** Rejected. `guest.Physics` reaches the live Jolt world directly and allows stepping/clearing physics during held inspection, which would poison forward scrubs and F5 branches.
- **Keep `FlyOrbitCam` duplicated in `packages/edit` and `packages/runner`:** Rejected. Moving `FlyOrbitCam` into `packages/inspect` (`edit → inspect`) guarantees identical camera feel between F4 and F8 and avoids drift.
- **Allow live-play orbiting (Unreal F8 Eject while unpaused):** Deferred. While unpaused, the game owns input and cursor lock; detaching during live play introduces input-routing ambiguities and risks desyncing recordings. Starting with held/scrubbing inspection solves the primary debugging loop cleanly and leaves live-eject open as a future extension if needed.

## Limits & risks

- **Pre-mortem — games emit bloated `WorldInspect` every tick:** A game populates fields on all 2,000 subjects even when unselected, making tick-scrubbing sluggish. *Mitigation:* Pass `selected: str` into `inspect.world`, strip unselected `fields` in `packages/inspect`, enforce the 512 KiB encoded reply cap, use `op: "track"` during DVR replay, and expose `world_us` and `truncated` in `state.json`.
- **Pre-mortem — `inspect.draw` mutates `GameShow` caches or persistent GPU resources:** Because `inspect.draw` takes `mut show` (for staging/scratch buffers) and `platform.Render`, a careless binding could overwrite a cached camera or call `replace_rgba`/`release_*`. *Mitigation:* Document that `inspect.draw` is staging-only (identical to ADR 0093's `editor.draw`), enforce zero `platform.Physics`, and validate that detached inspection + branching matches an uninspected control run.
- **Pre-mortem — key or cursor leaks across mode transitions:** Holding RMB while hitting F5, F8, F4, or clicking into F10 search could leave the cursor locked in relative mode or `W` stuck down. *Mitigation:* Route all exits through one `Play.release_inspect_grab()` helper, gate `LETTER_E` on `!looking`, and test every transition combination in Slice 2.
- **Pre-mortem — `say` marks or `sausage look` silently capture the wrong camera:** Detached free-cam overwriting `k.frame` would break plain `sausage look` and misalign screen-space `say` marks. *Mitigation:* Redraw the game camera on demand under `k.still` for plain `look`/`edit look`/`fights`, hide `say` marks while detached, and snap `Show me` (`F3`) back to Game Cam.
- **Known boundary:** Picking uses the bounds the game supplies (sphere/capsule/AABB/point/rect/circle), not per-triangle mesh intersections; complex concave props rely on coarse bounds plus click-cycling.
- **Known boundary:** In 2D games that render through `ui.View` without a `platform.Camera`, `inspect.world` must emit `InspectPane` (`world_to_px`) for attached picking, and `inspect.draw` must apply `view.view2d` (`center`, `zoom`, `y_up`) when `detached == true`.

## As built
