# ADR 0115: Held World Inspection, Free Camera, and Subject Picking (`packages/inspect`)

- **Date:** 2026-12-28
- **Status:** Proposed
- **Builds on:** [ADR 0008](0008-build-run-dev.md), [ADR 0020](0020-live-timeline-and-rolling-dvr.md), [ADR 0032](0032-core-math-geometry-and-rng.md), [ADR 0074](0074-core-and-optional-modules.md), [ADR 0085](0085-state-inspector.md), [ADR 0087](0087-decision-trace.md), [ADR 0093](0093-visual-editor.md), [ADR 0107](0107-dev-deck.md)
- **Amends:** [ADR 0093](0093-visual-editor.md) (`FlyOrbitCam` moves to `packages/inspect` and is shared), [ADR 0107](0107-dev-deck.md) (the deck gains a camera pill, a Subject Card, and `State` jump while held)

## Open questions

1. **Camera pose on a fresh F8 after resuming live play:** Should each new F8 hold start seamlessly on the current live game camera (resetting detach), or reopen at the last detached free-cam pose from earlier in the session? *(Recommended: always start on the current live game camera so the picture never jumps to a stale vantage point from minutes ago, while preserving `FlyOrbitCam.speed` and keeping the previous free-cam pose available via a `Last cam` button/shortcut.)*
2. **Games with `[targets] editor` (ADR 0093) but no `[targets] inspect`:** Should F8 automatically fall back to `editor.draw` for camera detach without subject inspection, or stay explicit and require `[targets] inspect` (with a one-line `edit.world_of(snapshot)` helper for scene-based games)? *(Recommended: stay explicit with `[targets] inspect`, plus a helper in `packages/edit`. That keeps `runner` and F8 completely independent of `packages/scene` and makes opt-in behavior predictable.)*
3. **CLI and agent inspection while held (`sausage dvr world` / `sausage dvr look --cam`):** Should Slice 4 expose the same read-only world snapshot and free-cam picture capture to CLI/agents, or keep ADR 0115 strictly interactive in the window? *(Recommended: include as Slice 4; it reuses the exact same `sausage_game_inspect` carrier with zero extra game code and lets agents inspect the same actors and angles the player sees.)*

## Context

### What is missing in `sausage dev`

Today `sausage dev` splits spatial navigation and time travel into two mutually exclusive modes:

- **F8 Hold & Tape** ([ADR 0020](0020-live-timeline-and-rolling-dvr.md), [ADR 0107](0107-dev-deck.md), [scrub.blood](../../packages/runner/src/scrub.blood)) freezes the simulation, lets you scrub or replay the rolling DVR tick-by-tick, inspect the F10 state tree ([state_part.blood](../../packages/runner/src/state_part.blood)), and read in-force `observe.decide` records ([ADR 0087](0087-decision-trace.md), [tape_part.blood](../../packages/runner/src/tape_part.blood)). However, while `p.scrub.on` is true, [frame.blood:256,295,323](../../packages/runner/src/frame.blood#L256) stops ticking the game, discards viewport pointer/key input, and only calls `p.game.draw(w, h)` from the game's own camera. You cannot fly to another angle, click an entity in the world to ask what it is doing, or scrub the tape from a close-up vantage point.
- **F4 Visual Editor** ([ADR 0093](0093-visual-editor.md), [editing.blood](../../packages/runner/src/editing.blood)) provides `FlyOrbitCam` ([cam.blood](../../packages/edit/src/cam.blood)), CPU ray picking, and an optional glue export `sausage_game_edit` ([glue.blood:196](../../packages/cli/src/glue.blood#L196)) that invokes `editor.draw(state, show, view, cam, lines)`. However, F4 explicitly blocks F8 and tape controls ([editing.blood:183-188](../../packages/runner/src/editing.blood#L183)), mutates authored `.scene.toml` files on disk, and `packages/edit` depends on `packages/scene`, `packages/scene_physics`, `packages/geo`, and `toml` ([edit/package.blood](../../packages/edit/package.blood)). Games with procedural worlds and dynamic physics actors—or 2D worlds—do not use `.scene.toml` for runtime entities and cannot use F4 to diagnose live gameplay moments (for example, flying up behind a receiver's hands on a 4th-down drop and stepping tick-by-tick through the catch gather).

### Code-verified ground truth in this repo

- **Optional library exports without bumping `HOT_ABI`:** `HOT_ABI` is `3u32` ([hot_guest.blood:8](../../packages/core/src/hot_guest.blood#L8)). `sausage_host_open` ([image.c:335](../../packages/host/csrc/image.c#L335)) resolves optional exports with `symbol(lib, ...)`, so `sausage_game_edit` and `sausage_game_request` load cleanly alongside libraries that omit them. `glue_source` ([glue.blood:41-139](../../packages/cli/src/glue.blood#L41)) leaves games without optional targets byte-identical.
- **Frame order and overlay composition:** In [frame.blood:310-325](../../packages/runner/src/frame.blood#L310), `p.show(...)` builds the deck's `ui.DrawList` *before* `p.game.draw(...)` submits the 3D frame; `render_frame` composites the deck overlay on top. Any world snapshot whose data appears in the deck (such as a clicked subject's readout) must therefore refresh before `p.show(...)`.
- **Cursor lock sharing:** [frame.blood:371-374](../../packages/runner/src/frame.blood#L371) computes `let hold = !p.turns_with_mouse() && (... || p.scrub.on || ...)` and calls `window.hold_cursor(hold)`. [editing.blood:160-169](../../packages/runner/src/editing.blood#L160) locks the cursor to relative mode (`kind: 4u32`) while dragging the camera and restores it on release.
- **Key collision under F8:** While held (`p.scrub.on`), [controls.blood:78-80](../../packages/runner/src/controls.blood#L78) binds both `KEY_ENTER` and `LETTER_E` (`101u32`) to `p.save_part()`, whereas `FlyOrbitCam` ([hands.blood:8,32](../../packages/edit/src/hands.blood#L8)) uses `W A S D Q E` for 6-DoF flight while RMB is held. Without gating `LETTER_E` on `!looking`, flying upward while held would export takes to disk.
- **Multi-viewport frames and geometry:** `Kept.frame.viewports` ([kept.blood](../../packages/runner/src/kept.blood)) retains the game's submitted `platform.Viewport` list (`rect` + `camera`, [types.blood:124-146](../../packages/platform/src/types.blood#L124)), including split-screen panes. `ui.screen_to_world_ray` and `ui.project_world` ([project.blood:14-36](../../packages/ui/src/project.blood#L14)) match the renderer's projection, and `core.Ray`, `core.Aabb.intersect_ray`, and `core.Sphere.intersect_ray` ([geometry.blood:6-96](../../packages/core/src/geometry.blood#L6)) already live in Ring 0.
- **Ship isolation:** `dev_in_ship` ([build.blood:88-99](../../packages/cli/src/build.blood#L88)) blocks dev packages (`host`, `guest`, `runner`, `edit`, `deck`, etc.), `dev/`, `editor/`, and `[targets] editor` from shipping in `app/`.
- **State tree jump:** `StateLook.set_find` ([state_part.blood:110](../../packages/runner/src/state_part.blood#L110)) already filters the F10 state tree by path prefix/substring, and `Play.watch` ([state_part.blood:157](../../packages/runner/src/state_part.blood#L157)) pins watched paths onto the tape.

### What other engines do

- **Unreal Engine** separates [Eject (`F8`) during Play In Editor](https://dev.epicgames.com/documentation/en-us/unreal-engine/in-editor-testing-play-and-simulate-in-unreal-engine) (detaching the viewport into a free-roam spectator camera to inspect actors), the extensible [Gameplay Debugger](https://dev.epicgames.com/documentation/en-us/unreal-engine/using-the-gameplay-debugger-in-unreal-engine) (game-defined per-actor diagnostic categories drawn over the viewport), the [Rewind Debugger](https://dev.epicgames.com/documentation/en-us/unreal-engine/animation-rewind-debugger-in-unreal-engine) (recording and scrubbing animation/state timelines), and the [Visual Logger](https://dev.epicgames.com/documentation/en-us/unreal-engine/visual-logger-in-unreal-engine) (per-frame actor logs + 3D shapes). *Adopted:* game-extensible per-subject fields and 3D overlays tied to a clicked actor, paired with timeline scrubbing from an arbitrary camera. *Rejected:* requiring separate opt-in recording sessions or four separate editor windows.
- **Godot 4.4+** adds [Game View Camera Override and Runtime Selection](https://docs.godotengine.org/en/stable/tutorials/editor/game_embedding.html) directly inside the embedded Game tab (separate 2D pan/zoom and 3D RMB+WASD modes, snapping back to the game camera when toggled off without losing the manual camera pose). *Adopted:* explicit 2D vs 3D world modes, in-window free-cam without a second viewport, and preserving the free camera pose on toggle. *Rejected:* embedding the game inside an editor window (already rejected in [ADR 0107](0107-dev-deck.md)).
- **Unity** uses [Scene View Navigation](https://docs.unity3d.com/Manual/SceneViewNavigation.html) beside a paused Game view. Practitioner reports consistently flag four sharp edges: cursor-lock conflicts when pausing/unpausing, double-rendering overhead from rendering both Scene and Game views, losing track of fast-moving objects when stepping frames without a persistent follow toggle, and accidentally mutating paused Play Mode state expecting edits to persist. *Adopted:* single-viewport replacement when detached (no double render), explicit read-only contract (zero risk of lost edits), one-key `Follow` across tick scrubs, and shared runner cursor-lock arbitration.
- **Tomorrow Corporation** ([custom tools tech demo](https://tomorrowcorporation.com/posts/how-we-make-games-at-tomorrow-corp-our-custom-tools-tech-demo)) pairs always-on rewind scrubbing with live visual inspection directly in the game viewport. *Adopted:* inspecting any tick in the rolling DVR without pre-arming a separate recorder.
- **Thin evidence:** No empirical study quantifies how often developers combine free-cam inspection with DVR scrubbing across genres. The design rests on documented engine mechanisms, practitioner complaints, and Sausage's concrete needs in procedural 3D and 2D games.

## Decision

Add **Held World Inspection** to `sausage dev`: when the game is held (`F8`), any game that opts in via `[targets] inspect` exposes its own definition of the "world"—pickable subjects (3D or 2D), game-defined diagnostic fields and 3D overlays, links to `observe.decide` and F10 State paths, and a read-only camera-overridden draw function. The runner lets you seamlessly detach into a free camera, click subjects, follow them as you scrub or replay the DVR tape, and snap back to the game camera—all without touching `.scene.toml`, mutating `GameState`, or shipping a single byte in `app/`.

### 1. Rings, Module Tiers, Reload Tiers, and Ship Isolation

| Package / Target | Ring | Module Tier (ADR 0074) | Reload Tier (`ARCHITECTURE.md`) | Owns |
| --- | --- | --- | --- | --- |
| `packages/inspect` *(new)* | Ring 1 | Dev (`caps: []`, zero FFI; deps: `core`, `platform`, `ui`) | Reloadable when linked into `sausage_glue`; outside ladder in `runner` | Game-facing world inspection types (`WorldInspect`, `Subject`, `Bounds`, `Field`, `InspectView`), shared `FlyOrbitCam` + `Cam2D` + `CamHands`, CPU `pick_subject` (3D ray + 2D point), `frame_subject`, `FollowMode` delta math, default highlight `DebugLine`s, caps & sanitization. |
| `packages/edit` | Ring 1 | Dev (`caps: []`, zero FFI) | Reloadable in `sausage_glue` | Reuses `inspect.FlyOrbitCam` (and `CamGrab`/`CamMove`) instead of duplicating camera math; optional `edit.world_of(SceneSnapshot)` helper. |
| `packages/deck` | Ring 1 | Dev (`caps: []`, zero FFI) | Outside ladder (lives in `runner`) | `SubjectCard` panel, bar camera/follow pill (`Game cam` / `Free cam` / `Follow`), `Tape` actor decision highlight/filter, `Open in State` action. |
| `packages/host` + `packages/runner` | Ring 2 | Dev (`allow_ffi` in `host`) | Outside ladder | Optional `sausage_game_inspect` symbol lookup (`HOT_ABI` stays `3u32`), `InspectPart` state (survives code reloads), seamless detach, split-screen picking, follow-on-scrub, cursor lock, trap recovery, `state.json` `inspect` view. Zero dependency on `scene`/`edit`. |
| `packages/cli` | Ring 1 | Dev | Outside ladder | `[targets] inspect` in `project.blood`, optional `sausage_game_inspect` export in `glue.blood`, `dev_in_ship` guard blocking `inspect`, `[targets] inspect`, and `inspect/`, `sausage guide inspect`, and (Slice 4) `sausage dvr world` / `sausage dvr look --cam`. |
| Consumer `inspect/` package | Ring 1 | Dev (`caps: []`, zero FFI) | Reloadable in `sausage_glue` | Two concrete functions (`world` and `draw`) defining what this game's world is. Never linked into `app/`. |

**Ship isolation:** `dev_in_ship` ([build.blood:88](../../packages/cli/src/build.blood#L88)) adds `"inspect"` to `engine_dev`, blocks any package under `inspect/`, and blocks the package named by `[targets] inspect`. `parse_project` ([project.blood:79](../../packages/cli/src/project.blood#L79)) requires `targets.inspect` to be a package distinct from `targets.ship` and `targets.game` (so `app/` can never pull `packages/inspect` transitively).

### 2. Game-Configurable World Contract

Games opt in via `sausage.toml`:

```toml
[targets]
inspect = "my_inspect"   # dev-only package; never ships in app/
```

That package exports two concrete functions (matching ADR 0093's closure-free pattern; `show` parameters are omitted automatically by `glue.blood` when `[targets] show` is empty):

```blood
namespace my_inspect

/// Describe the inspectable world at the current tick. Read-only on state and show.
/// `selected` is the currently selected subject's stable id (or ""), so detailed
/// `fields` and 3D `lines` need only be populated for the selected subject.
pub fn world(s: State, show: Show, selected: str) -> inspect.WorldInspect

/// Draw the world from `view.cam` (or `view.view2d` for 2D worlds) plus `lines`.
/// Read-only on state; `mut show` is permitted for scratch/staging caches only, as in `game.draw`.
pub fn draw(s: State, mut show: Show, view: inspect.InspectView, lines: [platform.DebugLine])
    needs { platform.Render, platform.Assets, platform.Physics }
```

Core types in `packages/inspect` (all `@derive(std.Json)`, zero FFI, game-agnostic):

```blood
namespace inspect

/// How this game's world is navigated right now. A game can return `.Locked` on menus/loading
/// screens and `.ThreeD` or `.TwoD` once gameplay is active.
@derive(Copy, Eq, std.Json)
pub enum WorldKind { Locked, ThreeD, TwoD }

/// Pick volume in world coordinates (3D metres or 2D world units).
@derive(Copy, Eq, std.Json)
pub enum Bounds {
    Sphere  { center: core.V3 = core.V3 {}, radius: f32 = 0.5f32 }
    Capsule { a: core.V3 = core.V3 {}, b: core.V3 = core.V3 {}, radius: f32 = 0.35f32 }
    Aabb    { box: core.Aabb = core.Aabb {} }
    /// Screen-sized 3D handle (0.25 m fallback), for markers/waypoints.
    Point   { at: core.V3 = core.V3 {} }
    /// 2D world-space bounds (used when `WorldKind == .TwoD`).
    Rect2D  { rect: core.Rect = core.Rect {} }
    Circle2D { center: core.V2 = core.V2 {}, radius: f32 = 16.0f32 }
}

@derive(Eq, std.Json)
pub struct Field {
    pub key: str = ""
    pub value: str = ""
    /// Optional accent for attention (e.g. warning/error/active state).
    pub tone: FieldTone = .Normal
}
@derive(Copy, Eq, std.Json)
pub enum FieldTone { Normal, Dim, Accent, Warn, Bad }

@derive(Eq, std.Json)
pub struct Subject {
    /// Stable across ticks (e.g. "athlete:14", "ball", "unit:42") so selection and Follow survive scrubbing.
    pub id: str = ""
    pub label: str = ""
    /// Optional grouping label & tint (e.g. "Offense", "Defense", "Projectile").
    pub group: str = ""
    pub color: core.Color = core.Color { r: 0.94f32, g: 0.71f32, b: 0.16f32, a: 1.0f32 }
    /// World point to frame, orbit, and track in Follow mode.
    pub anchor: core.V3 = core.V3 {}
    pub bounds: Bounds = Bounds.Point {}
    /// Optional link to `observe.decide` / timeline records (ADR 0087).
    pub actor: Option<u32> = .None
    /// Optional prefix/path in `GameState` for one-click jump into F10 State (ADR 0085), e.g. "game.field.who[5]".
    pub state_path: str = ""
    /// Short one-liner shown on hover and in the card header.
    pub summary: str = ""
    /// Detailed key/value readout. Populated primarily when `id == selected` to keep snapshots small.
    pub fields: Vec<Field> = []
}

@derive(std.Json)
pub struct WorldInspect {
    pub kind: WorldKind = .Locked
    /// Optional default camera seed when the game's last frame had no 3D viewport (e.g. 2D world bounds).
    pub default_cam: Option<platform.Camera> = .None
    pub default_2d: View2D = View2D {}
    /// Optional one-line context banner (e.g. "4th & 3 · Play live · tick 412").
    pub banner: str = ""
    pub subjects: Vec<Subject> = []
    /// Optional 3D debug lines (e.g. desired velocity, target arc, catch reach) drawn in X-ray overlay.
    pub lines: Vec<platform.DebugLine> = []
}

@derive(Copy, Eq, std.Json)
pub struct View2D { pub center: core.V2 = core.V2 {}, pub zoom: f32 = 1.0f32 }

@derive(Copy, std.Json)
pub struct InspectView {
    pub rect: core.Rect = core.Rect {}
    pub kind: WorldKind = .ThreeD
    pub cam: platform.Camera = platform.Camera {}
    pub view2d: View2D = View2D {}
    pub detached: bool = false
}
```

**Optional `sausage_game_inspect` glue export:** Generated in `glue.blood` only when `[targets] inspect` is set. It follows the exact carrier pattern of `sausage_game_edit` ([glue.blood:196-225](../../packages/cli/src/glue.blood#L196)):

- Takes `(inst: u64, width: f32, height: f32, body: [u8]) -> u64` returning a `core.HotReply` via `hot_read`.
- Capability restriction: `provide { guest.Render, guest.Physics, guest.Assets, guest.Host, guest.Telemetry(at) }` — **no** `mut h.state`, **no** `guest.Input`, `guest.Audio`, `guest.Window`, `guest.Haptics`, or `guest.AssetLoader`.
- Two request modes in `body`:
  1. `{"op":"world","selected":"..."}` → calls `<pkg>.world(h.state, p.show, selected)`, enforces caps & finite sanitization, returns JSON `WorldInspect` (never calls `Render.render_frame`).
  2. `{"op":"draw","view":...,"lines":[...]}` → calls `<pkg>.draw(h.state, mut p.show, view, lines)`, returns `{"ok":true}`.

**Bounds caps & Postel sanitization:** `packages/inspect` enforces `MAX_SUBJECTS = 4096`, `MAX_FIELDS = 64` per subject, `MAX_LINES = 4096`, `MAX_LABEL_BYTES = 128`, `MAX_VALUE_BYTES = 256`, rejects or skips subjects with non-finite `anchor`/`bounds` (recording a non-fatal warning count rather than propagating `NaN` or crashing), and notes truncated counts (`truncated_subjects`, `truncated_fields`, `truncated_lines`) in the card and `state.json`.

### 3. Seamless F8 UX, Camera Controls, Picking, and Follow

1. **Entering F8 Hold (`p.scrub.on`):**
   - Starts with `detached = false` (zero visual jump: the game's exact camera, including multi-pane split-screen, stays on screen).
   - If the game has `[targets] inspect` and `world.kind != .Locked`, the deck bar shows a compact camera pill (`Game cam`) beside the transport controls, and the viewport accepts hover/click/camera gestures anywhere outside the deck and Subject Card.
2. **Clicking before detaching (including split-screen):**
   - Left-click checks which viewport in `Kept.frame.viewports` contains `(mouse_x, mouse_y)` and casts `ui.screen_to_world_ray(vp.camera, vp.rect.w, vp.rect.h, mouse_x - vp.rect.x, mouse_y - vp.rect.y)` (or maps `(mouse_x, mouse_y)` through `View2D` for `.TwoD`).
   - Repeated clicks within 4 px cycle through overlapping hits nearest-first (matching `packages/edit`'s click cycling in [held.blood:11](../../packages/edit/src/held.blood#L11)).
   - Selection highlights the subject immediately (via screen-projected highlight rings/boxes in the deck overlay or appended `DebugLine`s) and opens the **Subject Card**, without forcing you out of the game camera.
3. **Seamless detach into Free Camera:**
   - The first **RMB drag**, **MMB drag**, **Shift+MMB drag**, **mouse wheel** over the viewport, or clicking **`Free cam`** in the bar seeds `FlyOrbitCam.of(vp.camera)` from the viewport under the mouse (falling back to `viewports[0]` or `world.default_cam`), sets `detached = true`, and hands drawing to `<pkg>.draw` across the full window.
   - **3D controls** (identical to F4 `packages/edit` via shared `inspect.FlyOrbitCam`):
     - `RMB` + mouse look + `W A S D Q E` fly + `Shift` 4× boost + wheel adjusts fly speed.
     - `MMB` drag orbits around `cam.target()`; `Shift + MMB` pans; wheel zooms.
   - **2D controls** (`.TwoD`, `inspect.Cam2D`):
     - `RMB` or `MMB` drag pans; `W A S D` pans (`Shift` boost); wheel zooms toward cursor.
   - **`C`** (or clicking `Game cam`) toggles back to `detached = false` without discarding the free camera pose; clicking `Free cam` or pressing `C` again returns to that vantage point during the same hold.
4. **Scrubbing from your vantage point & `Follow` (`F`):**
   - All F8 tape controls (`Left`/`Right`, `Shift+Left`/`Right`, `Home`/`End`, dragging the tape, `Space` replay, `L` loop, `[`, `]`, `-`, `=`, `Enter`) work continuously while `detached == true`. Your free camera stays anchored while the recorded simulation plays underneath it.
   - Pressing **`F`** (or clicking `Frame` / `Follow` on the Subject Card):
     - If not following: frames the selected subject (if detached, moves the camera to look at `anchor`; if still on Game Cam, detaches and frames it) and enables **Follow**.
     - While **Follow** is active: whenever the tick changes and `selected` is present in the new tick's `WorldInspect`, `cam.eye` (or `view2d.center`) translates by `new_anchor - prev_anchor`, preserving your exact orbit angle and distance as the subject runs, jumps, or dives. If `selected` does not exist at an earlier tick, the camera stays put and the card shows `Not present at tick T`.
     - Pressing `F` again (or panning/flying with WASD/Shift+MMB) unlocks Follow while keeping your current vantage point; orbiting (`MMB`) and zooming (`wheel`) keep Follow active around the moving subject!
5. **Key & Mouse Precedence (amending [ADR 0107 §4](0107-dev-deck.md)):**
   - Pointer ownership stays single-owner (`DeckPart.owns_mouse`, [deck_part.blood:177](../../packages/runner/src/deck_part.blood#L177)): clicks/wheel over the deck bar, tape, state tree, or Subject Card belong to the deck and never pick or move the camera.
   - Cursor lock: `Play.turns_with_mouse()` returns `true` when either F4 `editing` or F8 `inspect` has `grab != .None`, reusing [frame.blood:371](../../packages/runner/src/frame.blood#L371) and [editing.blood:160-169](../../packages/runner/src/editing.blood#L160).
   - **Resolving the `LETTER_E` collision ([controls.blood:78](../../packages/runner/src/controls.blood#L78)):** While `grab == .Look` (RMB held), `W A S D Q E` and `Shift` belong exclusively to camera flight; `LETTER_E` does **not** trigger `save_part()`. `Enter` always saves a take, and `E` continues to save when not flying.
   - While a deck text field has keyboard focus (`talk.typing || state.typing`) or F7 drawing is active, inspection keys (`F`, `C`, `Esc`, `WASDQE`) are suppressed.
   - Opening `F4` (Editor) suspends F8 inspection while F4 is open, per ADR 0107 §4 rule 3.

### 4. Subject Card, `observe.decide`, and F10 State Integration

When a subject is selected while held, `packages/deck` draws a compact **Subject Card** (square corners, neutral grey `#2b2c2a`, Barlow Semi Condensed + OpenMono, matching [ADR 0107 §3](0107-dev-deck.md)) pinned to the top-right corner (keeping clear of the deck at the bottom and collapsing gracefully in narrow windows):

- **Header:** color swatch, `subject.label`, `subject.group` badge, close (`×`) button.
- **Summary:** `subject.summary` (one-line high-signal status).
- **Actions row:** `Follow (F)` toggle, `Frame`, `Free cam / Game cam (C)`, and—when `!subject.state_path.is_empty()`—`State (F10)` (opens F10 State and calls `p.state.set_find(subject.state_path)` so every field of that entity is immediately visible and one click away from being starred as a watched tape lane).
- **Decision row (when `subject.actor` is `Some(id)`):** shows the latest in-force `observe.decide` record for `actor == id` at `p.scrub.at` (with tick age), and highlights that actor's rows in the Tape's Decisions column and tick ticks on the Events lane.
- **Fields list:** scrollable key/value rows from `subject.fields` with `FieldTone` coloring (up to `MAX_FIELDS`).

Hovering an unselected subject in the viewport draws a lightweight cursor tooltip (`label — summary`) without mutating selection.

### 5. Frame Execution Order, Caching, Trap Recovery, and Hot-Reload

In [frame.blood](../../packages/runner/src/frame.blood) when `p.scrub.on && !p.editing.on && !p.game.is_halted() && p.game.has_inspector()`:

1. **Mouse & key arbitration:** Deck claims clicks over deck + Subject Card first; remaining viewport pointer/keys update `InspectPart` (`FlyOrbitCam`/`Cam2D`, hover, LMB pick, `F`, `C`, `Esc`).
2. **Controls & DVR scrub/replay:** `p.controls(...)` (with `LETTER_E` gated on `!looking`) and `p.replay(x.ticks)` advance or seek `p.scrub.at`.
3. **World snapshot refresh (cached):** Only when `(p.scrub.at, p.instance, selected_id)` changed—or on first entry into F8—call `sausage_game_inspect` (`op: "world"`). Idle frames while orbiting/flying make **zero** `"world"` FFI calls.
4. **Follow delta:** If `follow` is active and `selected_id` moved between ticks, shift camera eye/center by `new_anchor - prev_anchor`.
5. **Deck overlay (`p.show`):** Draws bar + tape + Subject Card + hover tooltip using the cached `WorldInspect` and `Told` decisions.
6. **Scene draw:**
   - If `detached && world.kind != .Locked`: build `lines` (default selection wireframe/ring + `world.lines`) and call `sausage_game_inspect` (`op: "draw"`).
   - Otherwise: call `p.game.draw(w, h)` as today (and append any selection/world `DebugLine`s into `k.frame` before `present`, or project highlights in the overlay, so clicking a subject works even before detaching).

**Trap recovery:** If `sausage_game_inspect` traps in either `"world"` or `"draw"`, the runner catches it, sets `detached = false` and `inspect_failed_build = p.build`, restores `p.scrub.at` via `go_back(mut p, p.scrub.at)` (keeping the rolling DVR intact), clears partial `k.extras`, and shows the diagnostic in the deck's message area. A subsequent hot-reload clears `inspect_failed_build` and re-enables inspection automatically.

**Hot-reload survival:** Because `InspectPart` (camera pose, `detached`, `selected_id`, `follow`, `speed`) lives in `packages/runner` rather than inside the reloadable game library, saving a code edit while hovering over a bug at tick `T` preserves your exact camera angle and selected subject across the reload.

**Determinism, `look`, and `F7` notes:**
- `sausage loop run`, `sausage tape diff`, and exported takes are untouched: `inspect` never runs during ticks or replay verification, never touches `GameState`, and never writes to checkpoints.
- `sausage look` without flags continues to capture the game camera unless `--window` is passed (consistent with ADR 0107 §2). F7 notes taken while detached capture the detached viewport and record `{cam, selected}` in `note.json` (Slice 4).

### 6. Observability & Hard-Invariant Compliance

- **Game-agnostic:** `packages/inspect` knows only coordinates, bounds, labels, key/value fields, actor IDs, and state paths—zero game-specific concepts.
- **Rings:** `packages/inspect` is Ring 1 Dev (`caps: []`, zero FFI); only `packages/host` touches `dlsym`/`GetProcAddress`.
- **Zero-allocation hot paths:** Zero work while playing live; while held, `FlyOrbitCam.step`, `Cam2D.step`, `pick_subject`, and redrawing the Subject Card when unchanged are guarded with `@budget(max_heap_allocs: 0)`.
- **Dual parity & Postel's Law:** Every wire type derives `std.Json`; malformed JSON or unknown `op` returns structured `core.Diagnostic`; non-finite floats and oversized lists are clamped/reported, never propagated.
- **Observability:** `state.json` gains an `inspect` block (`available`, `detached`, `kind`, `cam`, `selected`, `follow`, `subjects`, `truncated`, `world_us`).

## Rollout

| Slice | Scope / files | Needs | Acceptance proof | State |
| --- | --- | --- | --- | --- |
| 1 | `packages/inspect` (types, caps/sanitization, shared `FlyOrbitCam` + `Cam2D` + `CamHands`, CPU 3D/2D `pick_subject` with click-cycling, `frame_subject`, follow math, highlight `DebugLine`s); migrate `packages/edit/src/cam.blood` to `inspect.FlyOrbitCam`; `packages/cli` (`[targets] inspect` in `project.blood`, optional `sausage_game_inspect` in `glue.blood`, `dev_in_ship` guard) | — | Unit tests covering sphere/capsule/AABB/point/Rect2D/Circle2D picking, overlapping click-cycling, NaN/cap sanitization, Follow delta across missing/present ticks, `@budget(max_heap_allocs: 0)` on `FlyOrbitCam.step`, `Cam2D.step`, and `pick_subject` over 1,000 subjects; `edit` tests stay green; `glue` test verifies byte-identical output without `[targets] inspect`; `sausage check` ship-guard test rejects `packages/inspect` and `[targets] inspect` in `app/`. | planned |
| 2 | `packages/host` (`sausage_game_inspect` optional symbol lookup in `image.c`, `raw.blood`, `session.blood`) + `packages/runner` (`inspect_part.blood`, `frame.blood`, `controls.blood`, `kept.blood`, `state.json` `inspect` view): seamless detach, multi-viewport picking, Follow across `scrub_to`/`replay`/`loop`, `LETTER_E` flight guard, cursor lock, trap recovery, reload survival | 1 | Runner tests: pressing F8 starts on Game Cam; LMB picks in pane 1 of a 2-pane split-screen; RMB+W/E flies without triggering `save_part`; scrubbing ticks updates Follow camera delta and preserves selection; `C` snaps back to Game Cam; trap inside `inspect.draw` recovers cleanly to `p.scrub.at` with DVR intact; hot-reload preserves camera pose and selection; a tape recorded with `[targets] inspect` replays bit-for-bit identically without it. | planned |
| 3 | `packages/deck` (`subject_card.blood`, bar camera/follow pill, `Tape` actor decision highlight, `Open in State` -> `StateLook.set_find`); `packages/cli` (`sausage guide inspect`); `examples/dev_proof --inspect` (including a minimal 3D + 2D fixture) and `compat/checks.toml` entry | 2 | Deck layout/hit tests for Subject Card in narrow/wide windows and `@budget(max_heap_allocs: 0)` on steady redraw; clicking `State (F10)` filters F10 to `subject.state_path`; `observe.decide` row matches `told.in_force(tick)` for `subject.actor`; `dev_proof --inspect` verifies F8 detach, pick, scrub-from-vantage, Follow, reload survival, and zero `inspect` symbols in shipped binary. | planned |
| 4 | CLI & agent inspection (`sausage dvr world [--select ID] [--json]`, `sausage dvr look --cam ...` / `--frame ID`) + F7 `note.json` free-cam metadata | 2, 3 | Headless CLI test queries `dvr world --json` while held, selects a subject, captures a free-cam PNG matching `inspect.draw`, and verifies refusals (`inspect.no_binding`, `inspect.not_held`, `inspect.locked`). | planned |

## Alternatives considered

- **Reuse F4 (`packages/edit`) and allow F8 scrubbing inside F4:** Rejected. `packages/edit` is built around `.scene.toml` documents, `packages/scene`, `scene_physics`, and disk-mutating transactions. Procedural/dynamic games (sports, physics sandboxes, 2D arcade games) do not author runtime actors in `.scene.toml` and should not have to pull `scene` or fake a `ResolvedScene` just to fly around a paused frame.
- **Let `game.draw` read raw input while held so each game builds its own free camera:** Rejected. Every game would re-implement fly/orbit controls, cursor locking, deck mouse arbitration, picking, and subject cards, and games would inevitably leak camera/debug state into `GameState` or break F8 key handling.
- **GPU color-ID picking or Jolt physics raycasts for picking:** Rejected. GPU readback stalls frames and breaks headless tests; Jolt raycasts miss 2D games, non-physics entities, and composite multi-body ragdolls (where a 15-body ragdoll should pick as one logical subject, not `body_id 247`). Explicit `Bounds` in `WorldInspect` are deterministic, zero-stall, and work identically for 3D ragdolls, sprites, and abstract markers.
- **Keep `FlyOrbitCam` duplicated in `packages/edit` and `packages/runner`:** Rejected. Moving `FlyOrbitCam` into `packages/inspect` guarantees identical camera feel between F4 and F8 and avoids drift.
- **Allow live-play orbiting (Unreal F8 Eject while unpaused):** Deferred. While unpaused, the game owns input and cursor lock; detaching during live play introduces input-routing ambiguities and risks desyncing recordings. Starting with held/scrubbing inspection solves the primary debugging loop cleanly and leaves live-eject open as a future extension if needed.

## Limits & risks

- **Pre-mortem — games emit bloated `WorldInspect` every tick:** A game populates 50 fields on all 2,000 subjects even when unselected, making tick-scrubbing sluggish. *Mitigation:* Pass `selected: str` into `inspect.world` and document the pattern of emitting detailed `fields` and `lines` only for `selected`; enforce `MAX_SUBJECTS` / `MAX_FIELDS` / `MAX_LINES` caps and expose `world_us` in `state.json`.
- **Pre-mortem — `inspect.draw` mutates `GameShow` caches in a way that lingers after returning to `Game cam`:** Because `inspect.draw` takes `mut show` (for staging/scratch buffers), a careless binding could overwrite a cached camera or UI list in `show`. *Mitigation:* Document that `inspect.draw` must treat `show` as staging-only (identical to ADR 0093's `editor.draw`); normal `game.draw` rebuilds its viewports every frame.
- **Pre-mortem — key collisions between flying and scrubbing:** Holding RMB to look while scrubbing with keyboard could collide with single-letter shortcuts (`E` save take, `L` loop). *Mitigation:* Gate `WASDQE` + `Shift` exclusively to flight whenever `grab == .Look`, keep arrow keys / `Space` / `Enter` unambiguous, and cover the `RMB + E` case in Slice 2 runner tests.
- **Pre-mortem — `WorldInspect` JSON serialization cost during `Space` replay while detached:** Calling `"world"` at 60 Hz during DVR replay could drop frames on large worlds. *Mitigation:* During active DVR replay (`p.scrub.replays`), if no subject is selected and `follow == false`, skip `"world"` refreshes until replay pauses or a subject is clicked; when a subject is selected/followed, refresh only that subject's anchor/fields at the replay tick.
- **Known boundary:** Picking uses the bounds the game supplies (sphere/capsule/AABB/rect), not per-triangle mesh intersections; complex concave props rely on coarse bounds plus click-cycling.
- **Known boundary:** In 2D games that render through `ui.View` without a `platform.Camera`, `inspect.draw` is responsible for applying `view.view2d` (`center`, `zoom`) to its canvas/stage transform.

## As built
