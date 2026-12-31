# ADR 0115: Held World Inspection, Free Camera, and Subject Picking (`packages/inspect`)

- **Date:** 2026-12-28
- **Status:** Accepted
- **Accepted:** 2026-12-28, by the user, with the recommendation of every open question
- **Builds on:** [ADR 0008](0008-build-run-dev.md), [ADR 0020](0020-live-timeline-and-rolling-dvr.md), [ADR 0032](0032-core-math-geometry-and-rng.md), [ADR 0057](0057-dev-request-and-reply.md), [ADR 0074](0074-core-and-optional-modules.md), [ADR 0085](0085-state-inspector.md), [ADR 0087](0087-decision-trace.md), [ADR 0093](0093-visual-editor.md), [ADR 0107](0107-dev-deck.md)
- **Requires:** [ADR 0107](0107-dev-deck.md) Slice 4 (for Slice 4b only: F7 `note.json` free-cam metadata)
- **Amends:** [ADR 0010](0010-record-and-loop.md) (a held reload defers automatic loop restart until live resume and tells `loop wait`), [ADR 0093](0093-visual-editor.md) (`FlyOrbitCam`, `CamGrab`, `CamMove`, `CamSpec`, and fixed-direction framing move to `packages/inspect`), [ADR 0107](0107-dev-deck.md) (the deck gains a camera/follow pill, a Subject Card, structured actor decisions, and exact `State` focus while held)

## Open questions (all three answered by the user on 2026-12-28, as recommended)

1. **Camera pose on a fresh F8 after resuming live play:** Should each new F8 hold start seamlessly on the current live game camera (resetting detach), or reopen at the last detached free-cam pose from earlier in the session? **Answered: always start on the current live game camera** so the picture never jumps to a stale vantage point from minutes ago, while preserving `FlyOrbitCam.speed` and keeping the previous free-cam pose reachable via a `Last cam` button / `Shift+C`.
2. **Games with `[targets] editor` (ADR 0093) but no `[targets] inspect`:** Should F8 automatically fall back to `editor.draw` for camera detach without subject inspection, or stay explicit and require `[targets] inspect` (with a one-line `edit.world_of(snapshot)` helper for scene-based games)? **Answered: stay explicit with `[targets] inspect`**, plus a helper in `packages/edit`. That keeps `runner` and F8 completely independent of `packages/scene` and makes opt-in behavior predictable.
3. **CLI and agent inspection while held (`sausage dvr world` / `sausage dvr look --cam`):** Should Slice 4a expose the same read-only world snapshot and free-cam picture capture to CLI/agents, or keep ADR 0115 strictly interactive in the window? **Answered: include as Slice 4a**; it reuses the exact same `sausage_game_inspect` carrier with zero extra game code and lets agents inspect the same actors and angles the player sees.

## Context

### What is missing in `sausage dev`

Today `sausage dev` splits spatial navigation and time travel into two mutually exclusive modes:

- **F8 Hold & Tape** ([ADR 0020](0020-live-timeline-and-rolling-dvr.md), [ADR 0107](0107-dev-deck.md), [scrub.blood](../../packages/runner_core/src/scrub.blood)) freezes the simulation, lets you scrub or replay the rolling DVR tick-by-tick, inspect the F10 state tree ([state_part.blood](../../packages/runner_core/src/state_part.blood)), and read in-force `observe.decide` records ([ADR 0087](0087-decision-trace.md), [tape_part.blood](../../packages/runner_core/src/tape_part.blood)). However, while `p.scrub.on` is true, [frame.blood:256,295,323](../../packages/runner_core/src/frame.blood#L256) stops ticking the game, discards viewport pointer/key input, and only calls `p.game.draw(w, h)` from the game's own camera. You cannot fly to another angle, click an entity in the world to ask what it is doing, or scrub the tape from a close-up vantage point.
- **F4 Visual Editor** ([ADR 0093](0093-visual-editor.md), [editing.blood](../../packages/runner_core/src/editing.blood)) provides `FlyOrbitCam` ([cam.blood](../../packages/inspect/src/cam.blood)), CPU ray picking, and an optional glue export `sausage_game_edit` ([glue.blood:196](../../packages/cli/src/glue.blood#L196)) that invokes `editor.draw(state, show, view, cam, lines)`. However, F4 explicitly blocks F8 and tape controls ([editing.blood:178-182](../../packages/runner_core/src/editing.blood#L178)), mutates authored `.scene.toml` files on disk, and `packages/edit` depends on `packages/scene`, `packages/scene_physics`, `packages/geo`, and `toml` ([edit/package.blood](../../packages/edit/package.blood)). Games with procedural worlds and dynamic physics actors—or 2D worlds—do not use `.scene.toml` for runtime entities and cannot use F4 to diagnose live gameplay moments (for example, flying up behind a receiver's hands on a 4th-down drop and stepping tick-by-tick through the catch gather).

### Code-verified ground truth in this repo

- **Optional library exports without bumping `HOT_ABI`:** `HOT_ABI` is `3u32` ([hot_guest.blood:8](../../packages/core/src/hot_guest.blood#L8)). `sausage_host_open` ([image.c:330-336](../../packages/host/csrc/image.c#L330)) resolves optional exports with `symbol(lib, ...)`, so `sausage_game_edit` and `sausage_game_request` load cleanly alongside libraries that omit them, and `Session.inspect` ([session.blood:270](../../packages/host/src/session.blood#L270)) is already taken by state-JSON serialization (so the new host method is `Session.inspect_world`). `HotGuest.tool` ([hot_guest.blood:27-29](../../packages/core/src/hot_guest.blood#L27)) is consumed by `hot_close_tool` ([hot_guest.blood:142,176](../../packages/core/src/hot_guest.blood#L142)) and dropped as `edit.Viewport` (`edit/carrier.blood:94`), so inspection needs a dedicated `HotGuest.inspect_tool` slot plus atomic dual-tool close helpers (`hot_close_tools` / `hot_show_close_tools`) to coexist cleanly with `[targets] editor`.
- **Frame submission, inset layout, and overlay composition:** `Memory.render_frame` ([kept.blood:864-885](../../packages/runner_core/src/kept.blood#L864)) refills `k.frame.*`, swaps and clears `k.extras`, and calls `present(ctx)` immediately unless `k.still` is set. `present(ctx)` ([kept.blood:597-606](../../packages/runner_core/src/kept.blood#L597)) supplies `k.deck` and `k.cards` overlays only when `!k.clean`. `p.show(...)` currently computes `k.covered` (the bottom safe inset read by `game.draw`, e.g. `games/ragball/game/src/look.blood:58`) and paints the deck in one pass ([deck_part.blood:133-145](../../packages/runner_core/src/deck_part.blood#L133), [frame.blood:310-324](../../packages/runner_core/src/frame.blood#L310)). Splitting deck layout/`k.covered` publication (before draw) from projection-dependent overlay painting (after `k.still` capture and before single `present(ctx)`) avoids both stale safe insets and 1-frame-stale viewports.
- **Pictures and `sausage look`:** `shoot` ([pictures.blood:29-57](../../packages/runner_core/src/pictures.blood#L29)) redraws `k.frame` directly, and non-window pictures are taken from four call sites: plain `look` ([frame.blood:152](../../packages/runner_core/src/frame.blood#L152)), `request --look` ([request.blood:242](../../packages/runner_core/src/request.blood#L242)), `edit look` ([editor.blood:25-38](../../packages/runner_core/src/editor.blood#L25)), and z-fight scans ([fights.blood:85-89](../../packages/runner_core/src/fights.blood#L85)). `shoot(..., whole: true)` reads `f.lines` directly without joining runner-side lines.
- **Physics mutation hazard:** `guest.Physics` ([guest/layers.blood:98-120](../../packages/guest/src/layers.blood#L98)) forwards straight to the live Jolt world ([runner/exports.blood:131-168](../../packages/runner_core/src/exports.blood#L131)); even read-only `state` borrows cannot stop `platform.Physics` from stepping or clearing Jolt. Inspection must never provide `guest.Physics`, and auxiliary clean `p.game.draw` calls while held must guard mutating physics exports behind a runner-side read-only latch. Existing game draws (e.g. `games/ragball/game/src/look.blood:58`, `examples/fireflies/game/src/spine.blood:126`) require `platform.Host`, so `inspect.draw` includes `platform.Host`.
- **Input, cursor lock, and timeline order:** In [frame.blood:254-308](../../packages/runner_core/src/frame.blood#L254), `p.controls`, `p.answer`, `p.set_tape` (where F5 branches via `branch_from` or resumes via `go_on`, [main.blood:337-351](../../packages/runner/src/main.blood#L337)), `p.request` (which can branch and re-hold in one frame, [request.blood:155-163](../../packages/runner_core/src/request.blood#L155)), and `p.replay` all alter hold state before draw. Held input uses `after_tick()` ([input.blood:117-128](../../packages/platform/src/input.blood#L117)), which retains held buttons/axes, so releasing inspection back to live play must suppress inspection-owned keys/mouse until physical release (as `StateLook.muted` does at [state_part.blood:116-136](../../packages/runner_core/src/state_part.blood#L116)). [controls.blood:78-81](../../packages/runner_core/src/controls.blood#L78) binds `LETTER_E` to `p.save_part()`, colliding with `FlyOrbitCam` `W A S D Q E` flight ([hands.blood:7,29-31](../../packages/edit/src/hands.blood#L7)).
- **Reload, loop, and trap mechanics:** `Play.load` ([main.blood:157-164](../../packages/runner/src/main.blood#L157)) preserves `p.scrub.on` and re-seeks `p.scrub.at`, but [frame.blood:71,90](../../packages/runner_core/src/frame.blood#L71) queues `wanted = .Some(.Looping)` when `p.tape.mode == .Looping`, and `cli/dev.blood:432` clears `outcome` for `sausage loop wait` ([cli/loop.blood:17,113,458-459](../../packages/cli/src/loop.blood#L458)). Pack-set changes ([frame.blood:79-90](../../packages/runner_core/src/frame.blood#L79), [pack_set.blood:52-65](../../packages/runner_core/src/pack_set.blood#L52)) deliberately resume and reset DVR history. `Play` has no `build` field; `p.dvr.build` is bumped by `took_over` ([main.blood:307](../../packages/runner/src/main.blood#L307)) and `start_again` ([main.blood:216](../../packages/runner/src/main.blood#L216)), including during trap recovery itself.
- **Types, transforms, decisions, State tree, and Ship guard:** `platform.Camera` derives only `Copy, std.Json` (not `Eq`, [types.blood:123](../../packages/platform/src/types.blood#L123)); `platform.DebugLine` derives only `Copy` ([types.blood:329-343](../../packages/platform/src/types.blood#L329)); `core.Transform2D`, `Color`, `V2`, `V3`, `Rect`, and `Aabb` derive `Copy, Eq, std.Json`; `deck.Action` is `Copy` ([bar.blood:82-84](../../packages/deck/src/bar.blood#L82)). Later panes cover earlier panes ([types.blood:139](../../packages/platform/src/types.blood#L139)). `Told.in_force` ([telemetry.blood:311-319](../../packages/runner_core/src/telemetry.blood#L311)) retains one decision per `(actor, part)`; `StateQuery.path` ([state_tree.blood:32-33,58-69,216-301](../../packages/observe/src/state_tree.blood#L32)) matches exact segment-bounded paths. `dev_in_ship` ([build.blood:89-99,149,436](../../packages/cli/src/build.blood#L89)) blocks dev packages and `reloaded_targets` ([glue.blood:10-23](../../packages/cli/src/glue.blood#L10)) feeds `caps: []`/FFI checks ([reload.blood:17-31](../../packages/cli/src/reload.blood#L17)).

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
| `packages/inspect` *(new)* | Ring 1 | Dev (`caps: []`, zero FFI; deps: `core`, `platform`, `ui`) | Reloadable when linked into `sausage_glue`; outside ladder in `runner` | Game-facing inspection types (`WorldInspect`, `TrackReply`, `Subject`, `Bounds`, `Field`, `Line`, `Line2D`, `InspectPane`, `InspectView`), shared `FlyOrbitCam` (with optional `roll_deg`) + `CamSpec` + `CamGrab` + `CamMove` + `Cam2D` + `CamHands` + fixed-direction `fit_aabb`, CPU `pick_subject` (3D ray + 2D inverse-transform), follow math, default highlight lines, caps & UTF-8-safe sanitization, and guest `InspectCache` carrier. |
| `packages/edit` | Ring 1 | Dev (`caps: []`, zero FFI) | Reloadable in `sausage_glue` | Depends strictly `edit → inspect`. Reuses `inspect.FlyOrbitCam`, `CamSpec`, `CamGrab`, `CamMove`, and `fit_aabb` (updating public `CamSpec` consumers in `edit/src/wire.blood:13-22` and `cli/src/edit_tests.blood:11`, preserving `ViewportKeep` JSON parity); keeps scene `Volume` occlusion framing, `LeftOn`/panel nav, and gizmo actions; optional `edit.world_of(SceneSnapshot)` helper. |
| `packages/deck` | Ring 1 | Dev (`caps: []`, zero FFI) | Outside ladder (lives in `runner`) | `SubjectCard` (included in `Deck.has`), split layout (`k.covered`) vs paint, bar camera/follow/retry controls (all `Copy` payload-free `deck.Action` variants), structured actor-aware `Tape` decision rows & actor tick marks, removable F10 path chip, 2D subject highlights & hover tooltip. |
| `packages/host` + `packages/runner` | Ring 2 | Dev (`allow_ffi` in `host`) | Outside ladder | Optional `sausage_game_inspect` symbol lookup (`HOT_ABI` stays `3u32`, `Session.inspect_world`), `InspectPart` state & `code_epoch` (survives reloads), scoped `k.still` submission-counted capture & shared `k.inspect_lines` overlay join (in both `present` and `shoot(..., whole: true)`), unified clean-picture capture helper with `k.physics_readonly` guard, multi-viewport picking, Follow-on-scrub, single cursor-release + input-mute-until-release path, trap recovery, deferred loop restart (`loop.held`), `state.json` `inspect` view. Zero dependency on `scene`/`edit`. |
| `packages/cli` | Ring 1 | Dev | Outside ladder | `[targets] inspect` in `project.blood` (`check_tables` + validation), `reloaded_targets` + optional `sausage_game_inspect` export & dual-tool close in `glue.blood`, `dev_in_ship` guard (`inspect`, `inspector/`, `[targets] inspect`), `sausage guide inspect`, `loop.held` handling in `loop.blood`, and (Slice 4a) `sausage dvr world` / `sausage dvr look --cam`. |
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

Core types in `packages/inspect` (all `@derive(std.Json)`, zero FFI, zero changes to `platform.Camera` or `platform.DebugLine`):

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
    /// Required unique non-empty id (<= 128 B) stable across ticks (e.g. "athlete:14", "ball").
    /// Empty, duplicate, or oversized IDs are rejected (never truncated) and counted in `skipped_invalid`.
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
/// Derives `Copy, std.Json` (not `Eq`, matching `platform.Camera` at `platform/types.blood:123`).
@derive(Copy, std.Json)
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
pub struct Truncated { pub subjects: u32 = 0u32, pub fields: u32 = 0u32, pub lines: u32 = 0u32, pub panes: u32 = 0u32, pub skipped_invalid: u32 = 0u32, pub byte_capped: bool = false }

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

/// Lightweight per-tick reply during active DVR replay (`op: "track"`).
@derive(std.Json)
pub struct TrackReply {
    pub kind: WorldKind = .Locked
    pub panes: Vec<InspectPane> = []
    pub banner: str = ""
    pub subject: Option<Subject> = .None
    pub lines: Vec<Line> = []
    pub lines_2d: Vec<Line2D> = []
    pub truncated: Truncated = Truncated {}
}

@derive(Copy, std.Json)
pub struct InspectView {
    pub rect: core.Rect = core.Rect {}
    pub kind: WorldKind = .ThreeD
    pub cam: platform.Camera = platform.Camera {}
    pub view2d: View2D = View2D {}
    pub detached: bool = false
}
```

**Guest carrier (`sausage_game_inspect`), dual-tool cleanup, and zero-physics isolation:**
Generated in `glue.blood` only when `[targets] inspect` is set, with a dedicated `HotGuest.inspect_tool: u64 = 0u64` slot (independent of `HotGuest.tool` owned by `packages/edit`). To avoid losing either box on close, `packages/core/src/hot_guest.blood` adds `hot_close_tools<T>(inst) -> (u64, u64)` and `hot_show_close_tools<T, S>(inst) -> (u64, u64)` (leaving existing `hot_close_tool` / `hot_show_close_tool` untouched so games without `[targets] inspect` keep byte-identical glue). When `[targets] inspect` is set, `sausage_game_close` atomically extracts both IDs and calls `edit.drop_tool(t0)` (if `[targets] editor` is also set) and `inspect.drop_cache(t1)`. If a trap already lost the guest box, both IDs return `0u64` and memory is reclaimed with the discarded instance.

- **No `guest.Physics` anywhere in `sausage_game_inspect`:** Inspection can never step, clear, or mutate the live Jolt world.
- **Three operations in `body` JSON:**
  1. `{"op":"world","view":Rect,"selected":"...","publish":true,"cache_id":N}` — provides only `{ guest.Host, guest.Telemetry(at) }` (no `Render`, no `Physics`, no `Assets`, no `mut h.state`). Calls `<pkg>.world(...)`, sanitizes/caps the result, and—only when `publish == true` (CLI queries in Slice 4a pass `publish: false` so they never clobber the interactive viewport's cache!)—converts & caches `lines` as `Vec<platform.DebugLine>` tagged with `cache_id` inside `h.inspect_tool`. Returns `WorldInspect` JSON.
  2. `{"op":"track","view":Rect,"selected":"...","cache_id":N}` — same restricted providers; runs once on every changed displayed tick during DVR replay (`p.scrub.replays == true`, including when `selected == ""`), caches `lines` tagged with `cache_id` in `h.inspect_tool`, and returns `TrackReply` (omitting unselected subjects).
  3. `{"op":"draw","view":InspectView,"cache_id":N,"highlight":Option<Bounds>,"color":Color}` — provides `{ guest.Render, guest.Assets, guest.Host, guest.Telemetry(at) }` (no `Physics`, no `mut h.state`). Validates `cache_id` against `h.inspect_tool` (using empty world lines if mismatched rather than stale lines), combines them with the default highlight wireframe for `highlight`, and invokes `<pkg>.draw(h.state, mut p.show, view, lines)`. Idle 60 Hz orbit/fly frames serialize only ~300 bytes of `InspectView`.

**Complete payload & sanitization caps:** Every variable-length field is bounded and UTF-8 char-boundary safe: `MAX_ID_BYTES = 128` (**rejected** if empty, duplicate, or oversized—never truncated, avoiding ID collisions), `MAX_GROUP_BYTES = 64`, `MAX_PATH_BYTES = 256`, `MAX_KEY_BYTES = 64`, `MAX_LABEL_BYTES = 128`, `MAX_SUMMARY_BYTES = 256`, `MAX_VALUE_BYTES = 256`, `MAX_BANNER_BYTES = 256`, `MAX_PANES = 16`, `MAX_SUBJECTS = 2048`, `MAX_FIELDS = 64` (kept **only** on `id == selected`; unselected fields are stripped and tallied in `truncated.fields`), `MAX_LINES = 512` (3D), `MAX_LINES_2D = 512` (2D). Hard encoded JSON reply caps: `MAX_WORLD_BYTES = 512 * 1024` for `world` and `MAX_TRACK_BYTES = 128 * 1024` for `track` (measuring the `WorldInspect`/`TrackReply` JSON payload before `HotReply` wrapping). The selected subject is always reserved ahead of unselected subjects so adding its detailed fields never evicts it; if fixed metadata alone exceeds the cap, the carrier returns a bounded `core.Diagnostic` (`inspect.payload_too_large`). Non-finite `anchor`/`bounds` are skipped and tallied in `truncated.skipped_invalid`.

### 3. Seamless F8 UX, Camera Controls, Picking, and Follow

1. **Entering F8 Hold (`p.scrub.on`) & `--dvr 0` / post-crash behavior:**
   - With retained DVR history (`p.dvr.oldest().is_some()`), F8 holds at the newest tick with `detached = false` (zero visual jump: the game's exact camera, including multi-pane split-screen, stays on screen).
   - With `--dvr 0` (no retained past), existing behavior is preserved ([controls.blood:50-54](../../packages/runner_core/src/controls.blood#L50)): F8 toggles the tape rather than holding, and inspection is unavailable (bar tooltip notes that DVR is off).
   - Post-crash F8 ([scrub.blood:86-102](../../packages/runner_core/src/scrub.blood#L86)) restores the last good tick (`scrub.head = .None`), where inspection works normally; resuming remains governed by existing crash-recovery rules.
   - When `world.kind == .Locked` (e.g. main menu), the camera pill is dimmed (`Locked`), `detached` is forced `false`, any active grab is released, and free-cam detach is suppressed until scrubbed to a `.ThreeD` or `.TwoD` tick.
2. **Deterministic picking (attached and detached, 3D and 2D):**
   - **Pane order:** Overlapping panes (from `world.panes` if non-empty, else `Kept.frame.viewports` in `.ThreeD`) are tested in **reverse order** (later panes cover earlier panes, [types.blood:139](../../packages/platform/src/types.blood#L139)). When a 3D frame has zero viewports, picking returns no hit safely.
   - **3D ray picking:** Casts `ui.screen_to_world_ray(vp.camera, vp.rect.w, vp.rect.h, mx - vp.rect.x, my - vp.rect.y)`, clips hits to `[vp.camera.near, vp.camera.far]` (`edit/pick.blood:62-68`), skips `Bounds.Point` behind `near` or containing ray origin, and breaks exact `t` ties by `Subject` index.
   - **2D picking:** Attached `.TwoD` uses `pane.world_to_px.inverse()` ([transform2d.blood:50-57](../../packages/core/src/transform2d.blood#L50)) inside `pane.rect` (skipping singular transforms where `inverse()` returns `.None`); detached `.TwoD` inverts the full-window `View2D`. Tests `Rect2D` and `Circle2D`, preferring closest-center with `Subject` index tie-break.
   - **Click cycling:** Repeated LMB clicks within 4 px cycle through overlapping hits nearest-first ([held.blood:13,326](../../packages/edit/src/held.blood#L13)).
3. **Seamless detach into Free Camera & honest exceptions:**
   - First **RMB drag**, **MMB drag**, **Shift+MMB drag**, **wheel** over the viewport, or clicking **`Free cam`** queues a detach intent resolved against the matched tick's topmost pane under the mouse (falling back to the last pane, then `default_cam` / `default_2d`), sets `detached = true`, and draws full-window via `<pkg>.draw`.
   - **Known detach exceptions:**
     - **3D:** `FlyOrbitCam.of` ([cam.blood:64-71](../../packages/inspect/src/cam.blood#L82)) clamps pitch to `±89°` and `reach` to `[0.2, 5000]`. `FlyOrbitCam` carries an optional `roll_deg: f32 = 0.0f32` seeded from `c.roll_deg` and zeroed on the first manual `turn(...)`. A split-screen pane expands to full window aspect when detached.
     - **2D:** `world_to_px` can represent arbitrary rotation, shear, or non-uniform scale, whereas `View2D` represents axis-aligned uniform scale and vertical reflection. Detaching from a representable pane computes `zoom = clamp(sqrt(abs(det)), 0.01, 10000.0)`, `y_up = det < 0.0f32`, and `center = inverse(pane_center)`; rotation/shear are dropped on detach, and singular transforms fall back to `default_2d`.
   - **3D controls** (identical to F4 via shared `inspect.FlyOrbitCam`): `RMB` look + `W A S D Q E` fly + `Shift` 4× boost + wheel fly-speed; `MMB` orbit; `Shift + MMB` pan; wheel zoom.
   - **2D controls** (`inspect.Cam2D`): `RMB` or `MMB` drag pans; `W A S D` pans (`Shift` 4× boost); wheel zooms keeping the world point under the cursor fixed.
   - **`C`** (or bar pill) toggles between `detached = false` (Game cam) and `detached = true` (Free cam) while preserving the free camera pose during the same hold. **`Shift+C`** (or `Last cam` button) restores the prior hold's free-cam pose.
4. **Scrubbing from your vantage point & `Follow` (`F`):**
   - All F8 tape controls (`Left`/`Right`, `Shift+Left`/`Right`, `Home`/`End`, drag tape, `Space` replay, `L` loop, `[`, `]`, `-`, `=`, `Enter`) work continuously while `detached == true`.
   - **`F`** (or `Follow` button): if unselected, no-op; if selected and not following, detaches (if needed), frames `subject.anchor`, sets explicit `follow_pivot = subject.anchor`, and enables **Follow**. While **Follow** is active:
     - Whenever `selected` is present at the new tick, camera translates by `new_anchor - follow_pivot` and sets `follow_pivot = new_anchor`.
     - If `selected` is absent at a scrubbed tick, the camera stays put, `follow_pivot` retains its last known value (preventing a jump when scrubbing back into range), and the card shows `Not present at tick T`.
     - Changing `selected` rebases `follow_pivot` immediately to the new subject's anchor.
     - Starting an `MMB` orbit while `follow == true` retargets the orbit around `follow_pivot` (never drifting to a stale `cam.target()` after an earlier `RMB` look!); wheel zoom keeps Follow active around `follow_pivot`; `RMB` look rotates around the eye while keeping Follow translation synced to `follow_pivot`; any manual translation (`W A S D Q E` fly in 3D, `W A S D` pan in 2D, or `Shift+MMB` pan) unlocks Follow while keeping your current vantage point.
5. **Single Input Owner, Key Precedence, Exit Cleanup, and Mute-Until-Release (amending [ADR 0107 §4](0107-dev-deck.md)):**
   - **Pointer ownership:** `Deck.has(x, y)` ([bar.blood:192](../../packages/deck/src/bar.blood#L192)) includes `SubjectCard.area`. `DeckPart.owns_mouse` ([deck_part.blood:179](../../packages/runner_core/src/deck_part.blood#L179)) keeps first-button ownership across bar, tape, state tree, and Subject Card.
   - **Unified grab release & input mute-until-release:** One `Play.release_inspect_grab(mute_to_game: bool)` helper clears `CamHands.held` scancodes, sets `grab = .None`, and restores the saved cursor mode (`editing.blood:148-157`). When `mute_to_game == true` (exiting back to live play via F8 `go_on`, F5 `.Recording` `branch_from` or other tape transitions in [main.blood:337-351](../../packages/runner/src/main.blood#L337), or CLI `dvr resume`/`branch`), it records a mute mask for seat 0's inspection-owned keys, mouse buttons, and bound movement/look contributions (preserving seats 1–3!) until physically released, preventing `after_tick()` ([input.blood:117-128](../../packages/platform/src/input.blood#L117)) from leaking `RMB`/`W` into the first live tick. Called on every transition: F8 resume, F5 branch/mode change, F4 open, `C`, CLI resume/branch, typing start (`talk.typing || state.typing`), focus loss, `WorldKind.Locked`, pack-set reset, and trap. `Play.turns_with_mouse()` is true iff `editing` or `inspect` holds an active grab.
   - **Key precedence while held:**
     1. Open `ask` owns F5/F6/F7 ([ask.blood:97-101](../../packages/runner_core/src/ask.blood#L97)); open `F4` suspends F8 inspection ([ADR 0107 §4](0107-dev-deck.md)).
     2. Deck text focus (`talk.typing || state.typing`) consumes all typing keys and cancels any active camera grab; inspection shortcuts (`F`, `C`, `Esc`, `WASDQE`) are suppressed.
     3. While `grab == .Look` (RMB held in 3D), `W A S D Q E` belong exclusively to flight (`LETTER_E` does **not** call `p.save_part()`, fixing [controls.blood:78-81](../../packages/runner_core/src/controls.blood#L78)); `Shift` accelerates flight *and* `Shift+Left/Right` still steps 60 ticks cleanly. `Enter` always saves a take; `E` still saves when `grab != .Look`.
     4. **`Esc`** (when no text field has focus): clears `selected` (and Follow) if a subject is selected; else snaps `detached = false` (Game cam) if detached; else no-op (never resumes play).
     5. **`Show me` (`F3`) and `say` marks:** While `detached == true`, screen-space `say` marks ([talk_part.blood:326-331](../../packages/runner_core/src/talk_part.blood#L326)) are hidden and the bar notes `Marks hidden in Free cam (C)`. Pressing `F3` or clicking `Show me` while detached releases grab, sets `detached = false`, and—if that message is already shown—reveals its marks without hitting `show_me`'s toggle-off branch ([talk_part.blood:173-188](../../packages/runner_core/src/talk_part.blood#L173)).

### 4. Subject Card, Structured Decisions, and Exact F10 State Focus

When a subject is selected while held, `packages/deck` draws a compact **Subject Card** (square corners, neutral grey `#2b2c2a`, Barlow Semi Condensed + OpenMono, [ADR 0107 §3](0107-dev-deck.md)) in the upper-right above the deck (collapsing smoothly in narrow windows). All new `deck.Action` variants (`ToggleFreeCam`, `ToggleFollow`, `LastCam`, `FrameSubject`, `OpenSubjectState`, `CloseSubject`, `ClearStatePath`, `RetryInspect`) are payload-free `Copy` enums matching [bar.blood:82-84](../../packages/deck/src/bar.blood#L82):

- **Header:** color swatch, `subject.label`, `subject.group` badge, close (`×` → `CloseSubject`) button.
- **Summary & truncation note:** `subject.summary`, plus a dim badge if `truncated` is non-zero.
- **Actions row:** `Follow (F)`, `Frame`, `Free/Game cam (C)`, and—when `!subject.state_path.is_empty()`—`State (F10)` (`OpenSubjectState`).
- **Exact F10 State focus (`Play.open_state_at(path)`):** Adds `StateLook.path: str` (empty = root tree). `open_state_at` opens State idempotently (never toggling it shut), sets `StateLook.path = path`, clears `find`, resets `from = 0`, and queries `observe`'s canonical segment-bounded `StateQuery.path` ([state_tree.blood:32-33,58-69,216-301](../../packages/observe/src/state_tree.blood#L32)). The State header renders a removable `[path ×]` chip (`ClearStatePath`) to return to the full root tree; clicking `×`, manually toggling F10, or typing in Find clears `StateLook.path`. `state.no_field` and `state.no_element` map to `"Path not present at tick T"`, distinct from an existing empty container (`"Empty"`).
- **Multi-part decisions (`observe.decide`, ADR 0087):** `runner/src/tape_part.blood` retains structured `ChosenRow { actor: u32, part: str, tick: u64, text: str }` before truncating the tape column to 16 rows. When `selected.actor` is `.Some(actor_id)`, the Subject Card reads **all** in-force rows with `record.actor == actor_id` directly from `told.in_force(tick)` (never hidden behind the 16-row tape cap!), displaying one row per independent `part` with tick age. In the Tape, rows matching `actor_id` are highlighted and per-actor event ticks are cached from `told.events`, invalidating whenever `selected.actor` or `told.events.len() + told.events.lost` changes.
- **Fields list & 2D overlays:** Scrollable key/value rows from `subject.fields` colored by `FieldTone`. Hovering an unselected subject (when `!p.scrub.replays`) draws a lightweight tooltip (`label — summary`). In `.TwoD`, selection outlines (`Rect2D`/`Circle2D`) and `world.lines_2d` render in the deck's `ui.DrawList` using the exact active pane / `View2D` projection.

### 5. Exact Frame Order, Clean Captures, Trap Recovery, and Reload Survival

In [frame.blood](../../packages/runner_core/src/frame.blood), the runner executes one deterministic path per frame:

1. **Per-frame reset & input collection:** Clear `k.inspect_lines` beside `k.presented = false` ([frame.blood:280](../../packages/runner_core/src/frame.blood#L280)). `p.take_mouse(...)` lets the Deck (including `SubjectCard.area`) claim pointer events first. Remaining viewport pointer/keys queue inspection intents (camera motion, hover, LMB pick, detach, `F`, `C`, `Esc`) without resolving against pre-scrub viewports yet.
2. **All timeline-changing operations:** Run `p.controls(...)` (with `LETTER_E` gated on `!looking`), `p.answer`, `p.set_tape` (handling held F5: `.Recording` calls `branch_from` with grab release + input mute; other modes call `go_on` with grab release + input mute), `p.request`, `p.replay`, and live ticks through [frame.blood:308](../../packages/runner_core/src/frame.blood#L308) inside the frame `try` block.
3. **Final inspection gate & end-of-frame hold edge:** Evaluate `inspect_active = p.scrub.on && !p.editing.on && !p.game.is_halted() && p.game.has_inspector() && p.inspect.failed_epoch != .Some(p.code_epoch)` **once** after step 2 (and reconcile on the catch path at [frame.blood:326-355](../../packages/runner_core/src/frame.blood#L326)). Only reset `detached` when `p.scrub.on` transitions from `true` at the end of the previous frame to `false` at the end of this frame—so an internal `branch_from` + `stand_still` inside a held `sausage request` ([request.blood:155-163](../../packages/runner_core/src/request.blood#L155)) preserves `detached`, camera pose, `selected`, and Follow!
4. **Deck layout & host safe-inset publication (before draw):** Compute `Deck.layout(...)` and publish `k.covered` so `game.draw` / `inspect.draw` read THIS frame's exact bottom safe inset via `platform.Host.facts()`.
5. **World/track refresh & intent resolution:**
   - Full cache key: `WorldKey { past: past_of(p), tick: p.scrub.at, assets: p.taken, selected: selected_id, view_w, view_h, detached }`.
   - **During active DVR replay (`p.scrub.replays == true`):** Always call `op: "track"` once per changed displayed tick (even when `selected == ""`), updating `kind`, `panes`, `banner`, `subject`, `lines`, and `lines_2d` (forcing `detached = false` and releasing grab if `kind == .Locked`), and mark `bounds_stale = true`. Hover is disabled during replay; an LMB pick intent or pause immediately runs full `op: "world"` so picking never tests stale bounds.
   - **While paused (`!p.scrub.replays`):** Refresh full `op: "world"` whenever `WorldKey` changed or `bounds_stale == true`.
   - Resolve queued pick/detach/Follow intents against THIS tick's matched snapshot and panes.
6. **Scoped single-present draw (`k.still` + `k.submissions`):**
   - `Memory.render_frame` increments `k.submissions` on every submission (independent of viewport count, supporting 2D games with 0 viewports).
   - **Attached (`!detached || world.kind == .Locked`):** Under `k.still = true` (restored via `defer`, [main.blood:328-329](../../packages/runner/src/main.blood#L328)) and `k.physics_readonly = true` (`defer` restored), call `p.game.draw(w, h)`. If `k.submissions > 0`, `k.frame` now holds THIS tick's exact viewports; if `k.submissions == 0`, the previous stored frame stays as today. Populate `k.inspect_lines` (default 3D highlight wireframe + `world.lines`, never written into `k.frame.lines`). Paint the Deck overlay (`p.show_paint(...)` with Subject Card, hover tooltip, `.TwoD` highlights), then call `present(ctx)` **once**.
   - **Detached (`detached && world.kind != .Locked`):** Save prior `k.frame` + `k.extras` before invoking `sausage_game_inspect` (`op: "draw"`) under scoped `k.still = true` (`defer` restored). If `k.submissions == 0`, restore prior `k.frame`, set `detached = false`, emit `inspect.nothing_drawn` (matching [editor.blood:34-36](../../packages/runner_core/src/editor.blood#L34)), and fall back to the attached game frame; otherwise commit the last submitted frame, paint the Deck overlay, and call `present(ctx)` **once**.
7. **Unified clean-picture helper & `look --window` parity:**
   - All four non-window picture callers—plain `look` ([frame.blood:152](../../packages/runner_core/src/frame.blood#L152)), `request --look` ([request.blood:242](../../packages/runner_core/src/request.blood#L242)), `edit look` ([editor.blood:25-38](../../packages/runner_core/src/editor.blood#L25)), and z-fight scans ([fights.blood:85-89](../../packages/runner_core/src/fights.blood#L85))—route through one `Play.with_clean_game_frame(...)` helper when `detached == true`. It saves `k.frame`, `k.extras`, `k.presented`, `k.inspect_lines`, and prior `k.still`/`k.clean`/`k.physics_readonly` (supporting nested captures via `defer`), sets `k.still = true`, `k.clean = true`, `k.physics_readonly = true`, clears `k.inspect_lines`, runs `p.game.draw(w, h)` to populate the clean game-camera frame of `p.scrub.at`, executes the caller (preserving `edit look`'s `p.game.edit` dispatch & reply!), and restores the detached display frame.
   - `k.physics_readonly = true` guards mutating Jolt exports in [runner/exports.blood:131-168](../../packages/runner_core/src/exports.blood#L131) (`step`, `clear`, body add/remove/modify), emitting `inspect.physics_write_blocked` instead of mutating live Jolt state during auxiliary clean redraws.
   - `present(ctx)` and `shoot(..., whole: true)` ([pictures.blood:48-57](../../packages/runner_core/src/pictures.blood#L48)) share one overlay/line composition routine so `look --window` while attached includes `k.inspect_lines`.
8. **Trap recovery & dedicated `code_epoch`:**
   - `Play` keeps `code_epoch: u64`, incremented **only** on `report.ok` inside `Play.load` ([main.blood:157](../../packages/runner/src/main.blood#L157))—never by `took_over` or `start_again`.
   - No per-op checkpoints are taken. On a trap in `"world"`, `"track"`, or `"draw"`:
     1. Latch `inspect.failed_epoch = Some(p.code_epoch)`, stop DVR replay (`p.scrub.replays = false`), call `release_inspect_grab(false)`, set `detached = false`, clear `k.inspect_lines` and `k.extras`, and restore `k.frame` / `k.still` / `k.physics_readonly`.
     2. Recover `p.scrub.at` via `go_back(mut p, p.scrub.at)` followed immediately by **`hush(p)`** ([scrub.blood:100-102,118-119](../../packages/runner_core/src/scrub.blood#L100)).
     3. Surface the error via `p.notice(...)` ([editing.blood:160](../../packages/runner_core/src/editing.blood#L160)) and emit `diagnostic` with `of: "inspect"`, then draw and present the game camera **once** in the same frame. If recovery itself traps, fall through cleanly to the existing halted-game path. *(Recovering a halted instance runs `on_reload` per ADR 0071, matching F4's boundary.)*
9. **Hot-reload survival & deferred loop restart (amending [ADR 0010](0010-record-and-loop.md)):**
   - `InspectPart` (camera pose, `detached`, `selected_id`, `follow`, `follow_pivot`, `speed`, `last_cam`) lives in `packages/runner`, so it survives hot-reloads cleanly.
   - While `p.scrub.on` is true, a successful `reload` or non-pack-reset `assets` change in [frame.blood:71,90](../../packages/runner_core/src/frame.blood#L71) sets `p.loop_deferred = true` instead of immediately queuing `wanted = .Some(.Looping)`, emits `loop` with `deferred: true`, and answers any `sausage loop wait` immediately with `loop.held` (`"the game is held at tick T; resume with F8 or `sausage request --resume`"`). When the user resumes live play (`go_on` — distinct from Space DVR replay!), `p.loop_deferred` is consumed to restart `.Looping` at `frame.blood:290`.
   - Pack-set changes ([frame.blood:79-90](../../packages/runner_core/src/frame.blood#L79), [pack_set.blood:52-65](../../packages/runner_core/src/pack_set.blood#L52)) explicitly exempt held reload survival: they clear `p.loop_deferred`, call `release_inspect_grab(false)`, reset inspection state, and follow their existing reset path. If a new build drops `[targets] inspect` or changes `WorldKind` to `.Locked`/`.TwoD`, `InspectPart` adapts cleanly without trapping.

### 6. Observability & Hard-Invariant Compliance

- **Game-agnostic:** `packages/inspect` knows only coordinates, bounds, labels, key/value fields, actor IDs, and state paths—zero game-specific concepts.
- **Rings:** `packages/inspect` is Ring 1 Dev (`caps: []`, zero FFI); only `packages/host` touches `dlsym`/`GetProcAddress`; `sausage_game_inspect` never provides `guest.Physics`, and auxiliary clean redraws latch `k.physics_readonly`.
- **Zero-allocation math + measured carrier budgets:** Zero work while playing live; `FlyOrbitCam.step`, `Cam2D.step`, `pick_subject`, and steady Subject Card redraws are guarded with `@budget(max_heap_allocs: 0)`. Full JSON `world`/`track`/`draw` paths are benchmarked separately on small (2-subject) and large (500-subject) fixtures.
- **Dual parity & Postel's Law:** Every wire type derives `std.Json`; malformed JSON or unknown `op` returns structured `core.Diagnostic`; non-finite floats, duplicate/empty/oversized IDs, and oversized payloads are sanitized and reported via `Truncated` or `inspect.payload_too_large`.
- **Observability:** `state.json` exposes an `inspect` block (`available`, `failed`, `detached`, `kind`, `cam`, `view2d`, `selected`, `follow`, `subjects`, `truncated`, `world_us`).

## Rollout

| Slice | Scope / files | Needs | Acceptance proof | State |
| --- | --- | --- | --- | --- |
| 1 | `packages/inspect` (types, `Line`/`Line2D`, `TrackReply`, `Truncated`, complete field/pane/banner/ID & 512 KiB / 128 KiB byte caps, shared `FlyOrbitCam` with `roll_deg` + `CamSpec` + `CamGrab` + `CamMove` + `Cam2D` + `CamHands` + `fit_aabb`, CPU 3D/2D `pick_subject` with reverse-pane order, near/far clipping, singular-transform guard, and click-cycling, Follow math, `InspectCache` with `cache_id` & `publish` flag); migrate `packages/edit` (`cam.blood`, `hands.blood`, `framing.blood`, `wire.blood:13-22`, `package.blood`) and `packages/cli/src/edit_tests.blood:11` to `edit → inspect`; `packages/core/src/hot_guest.blood` (`inspect_tool`, `hot_close_tools`, `hot_show_close_tools`); `packages/cli` (`project.blood:79,126`, `glue.blood:10-23` + `sausage_game_inspect` + dual-tool close, `build.blood:89,149,436` `dev_in_ship`); `AGENTS.md:10` | — | Unit tests for sphere/capsule/AABB/point/Rect2D/Circle2D picking, reverse-pane order, near/far clipping, singular 2D transform fallback, overlapping click-cycling, rejected empty/duplicate/oversized IDs, NaN + 512 KiB / 128 KiB byte caps + UTF-8 truncation + selected-subject priority, Follow anchor persistence across absent ticks; `@budget(max_heap_allocs: 0)` on `FlyOrbitCam.step`, `Cam2D.step`, and `pick_subject` over 1,000 subjects; carrier compile + JSON round-trip tests with nonempty 3D/2D lines both with and without `Show` and dual-tool close (including trap loss); `edit` `ViewportKeep` JSON parity + F4 camera tests pass; `glue` test verifies byte-identical output without `[targets] inspect` and `reloaded_targets` caps/FFI check on consumer inspector; `sausage check` tests both `dev_in_ship` call sites (`build.blood:149,436`) rejecting `packages/inspect`, `inspector/`, and `[targets] inspect`, plus combined `[targets] editor` + `[targets] inspect`. | built |
| 2 | `packages/host` (`image.c:330-336`, `raw.blood`, `session.blood` `Session.inspect_world`); `packages/runner` (`inspect_part.blood`, `frame.blood`, `controls.blood`, `kept.blood`, `exports.blood`, `pictures.blood`, `request.blood`, `editor.blood`, `fights.blood`, `main.blood`, `scrub.blood`, `talk_part.blood`, `state.json` `inspect` view); `packages/cli/src/loop.blood` (`loop.held` waiter wake) | 1 | Runner tests: F8 starts on Game Cam; split layout publishes current `k.covered` before attached capture; LMB picks in pane 1 of 2-pane split-screen and in a resized/letterboxed 2D game; RMB+W/E flies without calling `save_part`; RMB+W+F5/F8/F4/CLI-resume/focus-loss/typing release cursor, clear scancodes, and mute seat 0's inspection input until physical release (preserving seats 1–3); Follow pivot survives RMB look + MMB orbit and unlocks on W/A/S/D/Q/E/Shift+MMB; unselected replay runs `track` across `.ThreeD` → `.Locked` without drawing a menu; plain `look`, `request --step 1 --look`, `edit look`, `fights`, and `look --window` (attached + detached) all produce exact expected cameras and overlays; negative fixture attempting `Physics.step` inside clean `game.draw` is blocked (`inspect.physics_write_blocked`) and matches uninspected control state & physics hashes after forward scrub + F5 branch; detached `inspect.draw` submitting 0 frames emits `inspect.nothing_drawn`; trap in `"world"`/`"track"`/`"draw"` stops replay, recovers once via `go_back` + `hush`, latches `failed_epoch`, and recovers on new `Play.load`; held reload during `.Looping` stays held and wakes `loop wait` with `loop.held`, while pack-set reset clears hold cleanly; held `sausage request` preserves `detached`, camera, and selection; F3 while detached reveals already-shown `say` marks without toggling them off; `--dvr 0` and post-crash F8 behave as specified; measured orbit & replay frame times on 2-subject and 500-subject fixtures. | planned |
| 3 | `packages/deck` (`subject_card.blood`, `bar.blood` camera/follow/retry `Copy` actions & `Deck.has` & split layout/paint, `tape.blood` structured actor rows & actor tick marks, `state_part.blood` removable path chip, 2D highlights & tooltip); `packages/runner` (`deck_part.blood`, `tape_part.blood` pre-truncation `ChosenRow`, `state_part.blood` idempotent `open_state_at` via `StateQuery.path`); `packages/cli` (`sausage guide inspect`); `examples/dev_proof --inspect` (3D + 2D fixture) and `compat/checks.toml` entry | 2 | Deck layout/hit tests for Subject Card in narrow/wide windows, `Deck.has` blocking click-through, `@budget(max_heap_allocs: 0)` on steady redraw; `open_state_at` opens (never toggles shut), clears `find`/scroll, distinguishes empty vs missing paths, and returns to root via `ClearStatePath`; multi-part `observe.decide` test for an actor outside the top 16 tape rows with history-loss cache invalidation; `RetryInspect` clears `failed_epoch`; `dev_proof --inspect` proves F8 detach, pick, scrub-from-vantage, Follow, reload survival, and zero `inspect` symbols in shipped binary. | planned |
| 4a | `packages/cli/src/dvr.blood` (`sausage dvr world [--select ID] [--json]`, `sausage dvr look --cam ...` / `--frame ID`), `packages/runner/src/frame.blood`, `packages/runner/src/inspect_part.blood` (non-publishing `publish: false` CLI queries) | 2, 3 | Headless CLI test queries `dvr world --json` while held without clobbering the viewport's cached lines, selects a subject, captures a free-cam PNG matching `inspect.draw`, and verifies refusals (`inspect.no_binding`, `inspect.not_held`, `inspect.locked`). | planned |
| 4b | `packages/runner/src/notes_part.blood`, `packages/deck/src/mark.blood` (F7 `note.json` free-cam metadata `{cam, view2d, selected}` when taking notes while detached) | 2, 3, ADR 0107 Slice 4 | Note taken while detached captures the detached viewport and round-trips `{cam, view2d, selected}` in `note.json`. | planned |

## Alternatives considered

- **Reuse F4 (`packages/edit`) and allow F8 scrubbing inside F4:** Rejected. `packages/edit` is built around `.scene.toml` documents, `packages/scene`, `scene_physics`, and disk-mutating transactions. Procedural/dynamic games (sports, physics sandboxes, 2D arcade games) do not author runtime actors in `.scene.toml` and should not have to pull `scene` or fake a `ResolvedScene` just to fly around a paused frame.
- **Let `game.draw` read raw input while held so each game builds its own free camera:** Rejected. Every game would re-implement fly/orbit controls, cursor locking, deck mouse arbitration, picking, and subject cards, and games would inevitably leak camera/debug state into `GameState` or break F8 key handling.
- **GPU color-ID picking or Jolt physics raycasts for picking:** Rejected. GPU readback stalls frames and breaks headless tests; Jolt raycasts miss 2D games, non-physics entities, and composite multi-body ragdolls (where a 15-body ragdoll should pick as one logical subject, not `body_id 247`). Explicit `Bounds` in `WorldInspect` are deterministic, zero-stall, and work identically for 3D ragdolls, sprites, and abstract markers.
- **Pass `platform.Physics` into `inspect.draw` like `editor.draw`:** Rejected. `guest.Physics` reaches the live Jolt world directly and allows stepping/clearing physics during held inspection, which would poison forward scrubs and F5 branches.
- **Keep `FlyOrbitCam` duplicated in `packages/edit` and `packages/runner`:** Rejected. Moving `FlyOrbitCam` into `packages/inspect` (`edit → inspect`) guarantees identical camera feel between F4 and F8 and avoids drift.
- **Allow live-play orbiting (Unreal F8 Eject while unpaused):** Deferred. While unpaused, the game owns input and cursor lock; detaching during live play introduces input-routing ambiguities and risks desyncing recordings. Starting with held/scrubbing inspection solves the primary debugging loop cleanly and leaves live-eject open as a future extension if needed.

## Limits & risks

- **Pre-mortem — games emit bloated `WorldInspect` every tick:** A game populates fields on all 2,000 subjects even when unselected, making tick-scrubbing sluggish. *Mitigation:* Pass `selected: str` into `inspect.world`, strip unselected `fields` in `packages/inspect`, enforce complete field caps + 512 KiB / 128 KiB encoded reply caps, run `op: "track"` during DVR replay, and expose `world_us` and `truncated` in `state.json`.
- **Pre-mortem — `inspect.draw` mutates `GameShow` caches or persistent GPU resources:** Because `inspect.draw` takes `mut show` (for staging/scratch buffers) and `platform.Render`, a careless binding could overwrite a cached camera or call `replace_rgba`/`release_*`. *Mitigation:* Document that `inspect.draw` is staging-only (identical to ADR 0093's `editor.draw`), enforce zero `platform.Physics`, latch `k.physics_readonly` during auxiliary clean redraws, and validate equivalence against an uninspected control run.
- **Pre-mortem — key or cursor leaks across mode transitions:** Holding RMB+W while hitting F5, F8, F4, or clicking into F10 search could leave the cursor locked in relative mode or leak movement into the first live tick. *Mitigation:* Route all exits through one `Play.release_inspect_grab(mute_to_game)` helper with mute-until-release, gate `LETTER_E` on `!looking`, and test every transition combination in Slice 2.
- **Pre-mortem — `say` marks or non-window pictures capture the wrong camera:** Detached free-cam overwriting `k.frame` would break `sausage look`, `request --look`, `edit look`, and z-fight scans, and misalign screen-space `say` marks. *Mitigation:* Route all four non-window captures through `Play.with_clean_game_frame`, hide `say` marks while detached, and have `F3` reattach cleanly without toggling off already-shown marks.
- **Known boundary:** Picking uses the bounds the game supplies (sphere/capsule/AABB/point/rect/circle), not per-triangle mesh intersections; complex concave props rely on coarse bounds plus click-cycling.
- **Known boundary:** In 2D games that render through `ui.View` without a `platform.Camera`, `inspect.world` must emit `InspectPane` (`world_to_px`) for attached picking, and `inspect.draw` must apply `view.view2d` (`center`, `zoom`, `y_up`) when `detached == true` (rotation/shear are dropped on detach).

## As built

### Slice 1

2026-12-28. As planned but for this:

- **The export takes the body alone:** `sausage_game_inspect(inst, body) -> u64`, as `sausage_game_request` does, since `view` in the body has the size of the window. The answer to `draw` is `{"matched": bool, "lines": n}`: whether the library had the lines of that `cache_id`, and how many the game's `draw` got.
- **`publish` is false when it is left out,** so whoever forgets it does not clobber the lines of the window.
- **The last pane at the mouse decides,** also when nothing in it is hit: what is behind it cannot be seen there. Only a pane that shows nothing, such as a singular transform, lets the one behind it have the click.
- **`Bounds.Point` is a ball of 0.25 m, and 12 pixels to each side where that is more,** so that it can still be clicked far away.
- **Turning around a followed subject leaves it where it is in the picture,** and does not bring it to the middle: after a look with `RMB`, an `MMB` orbit does not jump. `roll_deg` goes with the first turn that turns something, not with the press alone.
- **What is over the size goes in this order:** metadata, the selected subject (if need be with fewer fields), lines, 2D lines, and then the other subjects as the game told them.
- **`[targets] inspect` may not name the package of `editor` either:** both have a `draw`, with other parameters.
- **`ViewportKeep` has one field more,** `cam.roll_deg`, which is always 0 in F4, as the editor opens upright on a game that tilts its picture. What was kept without it reads as before.
- **`edit.world_of(snapshot)`,** the helper for games made of scenes (open question 2), is not there yet. No slice has it.

### Slice 2

2026-12-28. The runner's part is as planned but for this:

- **The state of `InspectPart` is grouped:** Follow is one `inspect.Follow` (`on`, `pivot`), the flat camera one `inspect.Cam2D`, and all that is wanted in a frame one `Wants`. `has_last()` is asked of `last_kind`, and is no field.
- **The free camera takes over with the first thing that moves it:** a drag, the wheel or a key that flies. Holding `RMB` alone hides the cursor and leaves the picture. It begins at the pane under the mouse each time, and `C` goes back to where it was in the same hold. A new hold begins with the game's camera and keeps the selection.
- **`Shift+C` works for the same kind of world only:** a place in 3D is none in a flat world.
- **A click on nothing selects nothing,** and going back to the game's camera ends Follow.
- **Only what the camera had is muted:** the keys that flew it and the buttons that went down on the picture, until they are up or go down anew. Mouse movement is muted as long as such a button is down.
- **`F5` from a held loop ends it, and `dvr branch` does the same.** Both tell `loop` when that changed the tape, so that whoever waits for the loop hears of it.
- **A loop that waited starts over in the first frame in which the game is not held.** After `request --resume` that is the frame after it.
- **An answer of the inspector that cannot be read, or a refusal, latches `failed_epoch` too.** The game did not stop then, so `go_back` is left out.
- **When the game's own `draw` stops it while a picture is taken, the game is halted as ever.** That is no fault of the inspector.
- **`edit look` always asks the game's `editor`,** within the clean frame, so its answer is as before.
- **Blocked writes to the physics** are told once each time the game draws, with the name of the call in `field`: a call for which there is no answer gets 0.
- **Not there yet:** measured frame times with 2 and 500 subjects. `world_us` in `state.json` says what the last answer took.

### Slice 3

2026-12-28. The runner's part is as planned but for this:

- **The banner of the world is in the deck's line only while that has nothing else to say:** no tape is open and nothing was said.
- **`F3` while the camera is free goes back to the game's camera,** and moves in time only when the drawing of the shown message is not to be seen at the shown tick.
- **The card gets its decisions when something in it changed,** and not in each frame: another tick, another answer of the game, or other events.
- **Not run yet:** `dev_proof --inspect`. The runner's tests use the C game of `packages/runner/tests/game.c`, built with `INSPECT`, whose GPU takes no pictures. They prove which camera drew and what lies over it, and compare no pixels.

### Slice 4a

2026-12-28. `sausage dvr world`, `sausage dvr look` and `sausage dvr branch`, as planned but for this:

- **The runner's commands are `world` and `inspect_look`,** in `packages/runner/src/inspect_ask.blood`. They wait in `Play.views` and are answered once the frame is drawn, as `edit look` is, so they are of the tick that the window shows, also right after a hold in the same frame. A diagnostic `of: "inspect"` stays what it was: the inspector of the window failed.
- **Each asks for a world of its own, with `publish: false`,** and nothing of `InspectPart` takes it up. A look uses the lines that the library keeps for the window, with the window's `cache_id`, so they are about what the window has selected. The bounds that are lit are those of `--frame`, or else of the window's selection.
- **What a look needs to know about its camera is in `packages/inspect/src/look.blood`** (`LookAsk`, `Looked`, `find_subject`), so that both sides have it. `packages/cli` therefore links `packages/inspect`, and not only in its tests.
- **A look begins at the camera of the window,** the free one or the game's. `--cam` keeps its near and far; `--cam` with `--frame` looks at the subject from that side. A seventh number in `--cam` is the angle, as `--fov` is. A flat world takes `--frame` alone, and refuses the others with `inspect.flat_world`.
- **More refusals than planned:** `inspect.not_found` with the nearest id, also for `world --select`; `inspect.failed` while the window does not ask the inspector either; `inspect.nothing_drawn`. `inspect.not_held` says whether the game plays, stopped at a trap or has its editor open. A game that shows a menu still answers `world`.
- **An inspector that traps while somebody asks from outside** is latched as if the window had asked, and the shown tick is back. Whoever asked gets the trap as the answer.
- **`dvr branch` from the command line refuses `dvr.not_held`** when nothing is held. Without a request id the runner still says nothing.
- **The command `input` also reaches a held game with an inspector,** and not only F4, for `dev_proof --inspect`. It is refused while the game plays, and what is left of it goes with the hold.
- **Not run yet:** `dev_proof --inspect`, which is written and checked for types only, and has a world in 3D but none in 2D. The GPU of the runner's tests takes no pictures: they prove which camera the inspector drew from and that the window's frame, lines and camera stay, and not that a PNG has the right pixels.

### Slice 4b
