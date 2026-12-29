# ADR 0116: UI Primitives, Optional Composite Controls, and Headless UI Probes

- **Date:** 2026-12-28
- **Status:** Proposed
- **Builds on:** [ADR 0015](0015-rich-text-prompts-and-i18n.md), [ADR 0036](0036-ui-stage-transforms-canvas-and-fx.md), [ADR 0059](0059-shared-focus-dialogs-and-headless-navigation.md), [ADR 0063](0063-variable-fonts-tabular-figures-gpos-kerning-and-glyph-outlines.md), [ADR 0066](0066-text-paint-and-keyed-motion.md), [ADR 0067](0067-text-entry-in-the-state-and-controls-the-game-draws.md), [ADR 0074](0074-core-and-optional-modules.md), [ADR 0093](0093-visual-editor.md), [ADR 0107](0107-dev-deck.md)
- **Amends:**
  - [ADR 0015](0015-rich-text-prompts-and-i18n.md): adds `{link:<id>}...{/link}` spans and `TextLayout` hit-testing/geometry queries to `packages/text`
  - [ADR 0036](0036-ui-stage-transforms-canvas-and-fx.md) and [ADR 0067](0067-text-entry-in-the-state-and-controls-the-game-draws.md): adds single-line selection, programmatic `begin_writing`, `tabular_digits` on `Style`/`FontToken`, pointer-only hit targets, remembered layout sizes, wrapped labels, fixed-height virtual lists, and viewport-clamped popups/tooltips to `packages/ui`
  - [ADR 0074](0074-core-and-optional-modules.md) and `AGENTS.md`: adds Optional Ring 1 `packages/ui_kit` and Dev-only Ring 1 `packages/ui_probe` (listed in `dev_in_ship`)

## Open questions

1. **Separate optional `packages/ui_kit` vs. keeping composite controls in `packages/ui`?** Placing heavy composite controls (tables, selectable rich-prose viewer, and future multiline editor) in a separate Ring 1 optional package (`packages/ui_kit`, following `options_ui` and `input_ui`) keeps `packages/ui` lean for arcade/action games at the cost of a small public composition seam (`last_size`, `pointer_only`) and an extra `package.blood` dependency for games that want them. *(Recommended: separate `packages/ui_kit`.)*
2. **Dev-only `packages/ui_probe` vs. extending `packages/ui/src/inspect.blood`?** Putting semantic UI querying, 25-point occlusion sampling, and BFS focus-navigation pathfinding in a dev-only Ring 1 package (`packages/ui_probe`, blocked from production `app/` by `dev_in_ship`) enforces Hard Invariant 7 (Ship vs. Dev isolation) while exposing only a tiny read-only query seam on `packages/ui`; placing it in `packages/ui/src/inspect.blood` beside `dump_tree` avoids that seam but ships ~600 LOC of test automation into every game binary. *(Recommended: dev-only `packages/ui_probe`.)*
3. **Defer multiline `text_area` (with undo) until a real game or editor consumer drives it?** Neither `games/ragball`, `examples/fireflies`, `packages/edit`, nor `packages/deck` currently needs a multiline text editor, whereas all four benefit immediately from shaped hit-testing, wrapped labels, tabular digits, `begin_writing`, single-line selection, virtual lists, tooltips, and headless UI probes. *(Recommended: keep `ui_kit.text_area` as a `deferred` slice until a real consumer specifies soft-wrap, clipboard, and undo requirements.)*
4. **Tooltip rendering without mutating the finished view:** Render tooltips into a lightweight isolated overlay `View<()>` / `DrawList` appended onto `v.ctx.draws` after `finish_draws` (zero mutation of `ctx.nodes`/`ctx.spaces`/`ctx.clips`, zero re-`resolve`), rather than mutating the finished tree in place or delaying tooltips by an extra frame. *(Recommended: isolated overlay `DrawList` appended after `finish_draws`.)*

## Context

### Origin: Issue #8 prototype assessment

[Issue #8](https://github.com/precogg/sausage/issues/8) (`mrkordell/sausage`, branch `ui/together`, PRs #1–#11, 29 files, +10,786 / −35 lines) prototypes ten UI additions across `packages/ui` and `packages/text` and asks a direct architectural question: **which pieces belong in Sausage, and which belong in application code?**

Inspecting every file in the prototype against Sausage's current codebase (`packages/ui`, `packages/text`, `packages/edit`, `packages/deck`, `packages/options_ui`, `packages/cli/src/build.blood`) confirms one real engine bug, several genuinely missing primitives, and six structural problems in how the prototype packages them:

1. **Verified bug in current `packages/ui` (`emit.blood` + `focus.blood`):** In [emit.blood](../../packages/ui/src/emit.blood) (`emit_view`, lines 7–13), `place_drawing` transforms `ctx.pen.verts` in place from local canvas coordinates to target coordinates, and under `finish_draws` swaps `ctx.pen.verts` and `ctx.pen.indices` into `ctx.draws`. Yet [focus.blood](../../packages/ui/src/focus.blood) (`is_inside_clip`, lines 146–159) unconditionally reads `ctx.pen` with local-space unprojection. Any post-finish query against a `clip_shape` mask either panics out of bounds (`finish_draws`) or tests local coordinates against target-space vertices (`finish`).
2. **Real duplication already exists in engine tools:**
   - [outliner.blood](../../packages/edit/src/outliner.blood) (lines 214–247) and [skills/sausage/references/ui.md](../../skills/sausage/references/ui.md) manually re-implement fixed-height virtual scrolling (`rows_near`, clamping `v.scrolled().y` on shrink, declaring sentinel `"end"` panes, retaining focused rows and neighbors).
   - [outliner.blood](../../packages/edit/src/outliner.blood) (`cut_end`/`cut_front`), `packages/deck` ([ADR 0107](0107-dev-deck.md)), and game menus all need width-constrained plain labels with ellipsis and `truncated` reporting using `ctx.fonts`/`ctx.mono`, which `text.Kit` + `v.rich` do not provide without separate font registration and allocation.
   - [letters.blood](../../packages/ui/src/letters.blood) (`measure_font` / `emit_line`) ignores OpenType tabular figures (`Face.tabular`, `FontMetrics.figure`) even though [packages/text/src/layout.blood](../../packages/text/src/layout.blood) (lines 74–82, [ADR 0063](0063-variable-fonts-tabular-figures-gpos-kerning-and-glyph-outlines.md)) already computes them for `text.Kit`.
   - `packages/edit` and `packages/deck` need programmatic focus+edit entry (`begin_writing`) and `Ctrl+A` / selection on single-line text inputs without leaking shortcut keys into typed text.
3. **Prototype flaws that must not be adopted as-is:**
   - **Monolith bloat & Ship/Dev violation:** Dumping all ~4,600 implementation lines—including 675 lines of test-driver BFS pathfinding (`probe.blood`)—into `packages/ui` nearly doubles the package and links test automation into production `app/` builds, violating Hard Invariant 7 (`dev_in_ship` in [build.blood](../../packages/cli/src/build.blood)).
   - **Duplicated text pipelines:** Prototype `labels.blood` adds a *third* combining-mark and line-breaking implementation (diverging from `text/src/layout.blood`'s CJK/Kinsoku/hyphen rules and `ui/src/text_box.blood`'s grapheme rules). Prototype `typography.blood` (462 LOC) re-implements `tabular_digits`, `U+FFFD` fallback, and `TextPaint` shadow/outline/fx glyph emission (`paint_number` duplicating `emit_label`), while `TypeSpec` (104 bytes `@derive(Copy)`) triggers Blood's `large_copy_struct` lint.
   - **Abstraction leaks & dummy-canvas hacks:** Both prototype `multiline.blood` and `table.blood` insert fake empty `v.canvas("size"/"room", ...)` nodes just to smuggle previous-frame layout dimensions through `ctx.sizes` ([emit.blood](../../packages/ui/src/emit.blood), line 23). Prototype `table.blood` encodes pointer-only grips via an implicit `focus_idx == -1` invariant in `focus.blood` (which immediately caused an unsafe-click bug in `probe.blood` until patched in PR #11) and leaks `Msg: Copy + std.Storable`. Prototype `search.blood` adds a widget-specific `erases: u64` field to `FocusEntry<Msg>` and overloads `Node.extra` on `.Button`. Prototype `multiline.blood` smuggles waiting clicks through `Writing.click.u` using a `AREA_WAITS = 2.0` sentinel.
   - **Post-finish mutation & temporal-coupling hazards:** Prototype `View.take_wheel` mutates the *previous* frame's node positions and re-runs `resolve` before `begin`, corrupting `find_rect`, `probe`, `prose_hit`, and `clip_shape` if called out of order. Prototype `View.tooltip` appends nodes to the *finished* tree and re-runs `resolve(mut ctx)` across the entire view once per active tooltip, plus embeds a 4,096-triangle Sutherland-Hodgman polygon clipper just to check keyboard focus visibility under stencil masks.
   - **Localization & scaling traps:** Prototype `ProseLink.find(layout, id, "the rules")` matches raw English substrings outside markup, breaking i18n ([ADR 0015](0015-rich-text-prompts-and-i18n.md)); `read_prose` introduces a manual side-channel `Vec<ProseEvent>` instead of Sausage's `msgs` dispatch. Prototype `virtual_list.blood` runs an O(N) linear scan (`list_place`) across all `count` rows whenever a focused row moves or is deleted, and uses an 81-state (`3^4`) `list_ahead` predictor across 4 seats. Prototype `multiline.blood` creates O(N) UI nodes and measures every line in the document every frame, and stores up to 8 KiB of undo history + transient drag state directly in `HotState` (serialized at 1 Hz DVR checkpoints).
   - **Unverified allocation budgets:** None of the prototype controls were verified under native `@budget(max_heap_allocs: 0)` (Hard Invariant 4).

### What other engines do

- **Dear ImGui (`ImGuiListClipper`, Tables):** [`ImGuiListClipper`](https://github.com/ocornut/imgui/blob/master/imgui.h) assumes uniform fixed row height; developers consistently hit clipping jitter and pop-in when mixing variable-height wrapped rows unless they pre-compute heights externally, while ImGui tables decouple column widths from row submission via explicit column sizing policies. *Adopted: fixed-height virtualization with explicit caller-owned data; decoupled column-width calculation. Rejected: global implicit clipper state.*
- **`egui` (`egui_extras::TableBuilder`):** [`TableBuilder`](https://docs.rs/egui_extras/latest/egui_extras/struct.TableBuilder.html) separates heavy table widgets into an opt-in `egui_extras` crate rather than core `egui`, provides separate `rows` (fixed height) and `heterogeneous_rows` (caller-supplied height iterator), and lets callers control sorting while the widget renders headers and cells. *Adopted: opt-in separation (`packages/ui_kit`) and caller-owned data/sorting.*
- **Unity UI Toolkit (`ListView`, `MultiColumnListView`):** [`ListView`](https://docs.unity3d.com/6000.0/Documentation/Manual/UIE-uxml-element-ListView.html) and [`MultiColumnListView`](https://docs.unity3d.com/6000.0/Documentation/Manual/UIE-uxml-element-MultiColumnListView.html) recycle a small pool of elements, and developers frequently report focus loss during rebinding/refresh and performance cliffs under `DynamicHeight` or accidental `Rebuild()`. *Adopted: keyed focus identity across reorders/deletions and fixed-height-first virtualization.*
- **Godot (`RichTextLabel`, `TextEdit`, `Control`):** [`RichTextLabel`](https://docs.godotengine.org/en/stable/classes/class_richtextlabel.html) attaches `[url=meta]` spans directly in markup (or `push_meta`) so links survive translation and word-order changes; [`TextEdit`](https://docs.godotengine.org/en/stable/classes/class_textedit.html) is kept separate from `LineEdit`/`Label` because its undo/highlighting/wrapping overhead causes frame drops when misused for display; [`Control`](https://docs.godotengine.org/en/stable/classes/class_control.html) supports custom tooltip factories clamped to the viewport. *Adopted: markup-native `{link:id}` spans in `packages/text`, strict separation of multiline editing from labels/single-line inputs, and viewport-clamped custom tooltip bodies.*
- **Playwright (Locators & Actionability):** [Playwright actionability](https://playwright.dev/docs/actionability) checks visibility, stability (not animating), hit-target reception (not occluded), and enabled state before dispatching real input rather than injecting synthetic widget callbacks. *Adopted: `packages/ui_probe` validates sight, `Motions` stability, occlusion (including `pointer_only` items), and focusability, then emits real `SeatNav` input for the next frame.*
- **Thin evidence:** Engine forum/documentation complaints reflect qualitative developer friction rather than controlled benchmarks; Sausage's own allocation and frame-time budgets must be proven directly on native builds in each slice.

## Decision

Partition the Issue #8 patterns cleanly across **three engine layers** and **application code**, keeping core `packages/ui` small, zero-allocation, and ship-clean while enforcing Hard Invariant 7 (`dev_in_ship`).

| Package / Layer | Ring | Module Tier (ADR 0074) | Reload Tier | Role |
|---|---|---|---|---|
| `packages/text` *(existing)* | Ring 1 (`caps: []`, zero FFI) | Optional — UI & Input | Reloadable in `game/` | Shared combining-mark/grapheme & line-breaking helpers, `{link:<id>}...{/link}` markup spans, `TextLayout` hit-testing & line/span geometry |
| `packages/ui` *(existing)* | Ring 1 (`caps: []`, zero FFI) | Optional — UI & Input | Reloadable in `game/` | Post-finish mask hit-testing fix, `Style.tabular_digits`, `View.label`/`fit_text`/`layout_label`, `View.begin_writing`, `TextBuf` selection, `View.last_size`, explicit `pointer_only`, `View.virtual_list`, `place_popup`/`View.tooltip` overlay, minimal read-only query seam |
| `packages/ui_kit` *(new)* | Ring 1 (`caps: []`, zero FFI) | Optional — UI & Input | Reloadable in `game/` | Opt-in composite widgets built strictly on `packages/ui` + `packages/text` public APIs: columnar sortable/resizable `table`, selectable rich `prose` viewer, and *(deferred)* virtualized `text_area` |
| `packages/ui_probe` *(new)* | Ring 1 (`caps: []`, zero FFI) | **Dev / CLI Only** *(never ships)* | Tests / `dev/` / `runner` | Headless semantic UI locators, actionability/occlusion checks, and `SeatNav` click/BFS-step input synthesis; added to `dev_in_ship` in [build.blood](../../packages/cli/src/build.blood) and `AGENTS.md` |
| Application code | Game / Tool (`game/`, `editor/`, `deck/`) | N/A | N/A | Search bars with Clear buttons and app-bound shortcuts (`Input.bind_keys`), heading-level presets, custom sorting/filtering models, clipboard policy |

### 1. Post-Finish Frame Immutability & Shaped Hit-Testing Fix (`packages/ui`)

Fix the verified `clip_shape` bug in [canvas.blood](../../packages/ui/src/canvas.blood), [emit.blood](../../packages/ui/src/emit.blood), [focus.blood](../../packages/ui/src/focus.blood), and [view.blood](../../packages/ui/src/view.blood):

- Track `DrawingPlace { Local, PlacedInPen, PlacedInDraws }` on `Context` (reset to `.Local` in `begin`, set to `.PlacedInPen` in `finish`, `.PlacedInDraws` in `finish_draws`).
- `is_inside_clip` tests local canvas coordinates while `.Local` and target-space `p` against `ctx.pen` (`.PlacedInPen`) or `ctx.draws` (`.PlacedInDraws`), bounds-checking both `vert + verts` and `index + indices` and rejecting mismatched vertex indices safely instead of trapping.
- **Frame immutability invariant:** After `finish` or `finish_draws`, `ctx.nodes`, `ctx.spaces`, `ctx.clips`, and `ctx.focus_items` are **never mutated** until the next `begin`. Nothing in `packages/ui` mutates a finished frame's geometry (rejecting `View.take_wheel` and in-place `tooltip` tree mutation).

### 2. Unified Text Pipeline: Shared Breaking, Tabular Digits, Plain Labels, and Markup Links (`packages/text` + `packages/ui`)

Eliminate text-logic duplication between `packages/text` and `packages/ui`:

- **Shared pure text helpers in `packages/text`:** Expose `text.is_mark(c: u32)`, `text.next_cluster(bytes: [u8], at: u64) -> u64`, `text.prev_cluster(bytes: [u8], at: u64) -> u64`, and `text.may_break(left: u32, right: u32) -> bool` from [packages/text/src/layout.blood](../../packages/text/src/layout.blood) so `ui/src/text_box.blood` and wrapped labels share one Unicode/CJK/Kinsoku boundary rule.
- **Tabular digits on `ui.Style` and `.theme.toml` (replaces `typography.blood`):**
  - Add `pub tabular_digits: bool = false` to `ui.Style` and `ui.FontToken` (round-tripped in [theme_toml.blood](../../packages/ui/src/theme_toml.blood); `FontTokens.number` defaults to `tabular_digits: true`).
  - Expose `FontMetrics.tabular_glyph(m, ch) -> Option<(u32, FontGlyph, f32, bool)>` in `packages/text` using its already-computed `tabular` and `figure` tables.
  - Update `measure_font` and `emit_line` in [letters.blood](../../packages/ui/src/letters.blood) to honor `st.tabular_digits` (suppressing kerning on substituted digits and centering narrow digits in the face's figure cell). Every `v.text`, `v.button`, `v.label`, and `v.slider` gains tabular figures and full `TextPaint` support with zero duplicated glyph-emission code.
  - Add `Style.scaled(factor: f32) -> Style` (scaling `size`, `scale`, and `text_paint` outline/glow/shadow proportionally) and `View.measure_text(words, style) -> (f32, f32)` — eliminating the 104-byte `TypeSpec` struct and `HeadingLevel` enum.
- **Width-constrained plain labels (`packages/ui`):**
  - Provide `View.fit_text(words, style, room, ellipsis) -> LabelLine`, `View.layout_label(words, style, room, mut lines, opts) -> LabelSize`, and `View.label(key, words, room, cfg, opts) -> LabelSize` using `text.may_break` and `text.next_cluster`.
  - Unlike the prototype (which emits up to 512 `.Text` child nodes into a `.Col`), `View.label` stores its wrapped line slices in a reusable arena `Context.label_lines: Vec<LabelLine>` (cleared on `begin`, zero steady-state allocations) and emits **one** `.Label` node carrying `truncated: bool` and line range—keeping `dump_tree` compact and letting `ui_probe` read `truncated` directly without manual `with_truncated` plumbing!
- **Localization-safe links & hit-testing in `packages/text`:**
  - Add `Token.Link { id: str }` and `Token.EndLink` (`{link:<id>}...{/link}`) to [packages/text/src/markup.blood](../../packages/text/src/markup.blood), with optional link-ID validation in `text.Vocabulary` and `sausage check` locale parity checks (matching `{event:...}` and `{icon:...}`).
  - Record resolved glyph ranges in `TextLayout.links: Vec<LinkSpan>` (`id: NameId`, `from: u32`, `to: u32`) alongside `TextLayout.names`.
  - Expose `TextLayout.line_box(i) -> core.Rect`, `TextLayout.hit_test(p: core.V2, shown: u32) -> LayoutHit { caret: u32, link: Option<NameId> }`, and `TextLayout.span_rects(from, to, mut out: Vec<core.Rect>)` (zero-alloc into caller's `Vec`) in [packages/text/src/layout.blood](../../packages/text/src/layout.blood).

### 3. Missing Core Primitives in `packages/ui`

Add five small, orthogonal primitives that remove every abstraction leak found in the prototype:

1. **Programmatic editing (`View.begin_writing`):** `View.begin_writing(id: u64, seat: u32) -> bool` requests that `seat` begin editing a declared `.TextInput` in this frame (subject to dialog/seat/focus-set reachability). When granted, keys/text from the opening trigger are consumed cleanly without leaking into the box, and game calls take priority over subsequent calls. Replaces widget-specific shortcut wiring inside `ui`.
2. **Single-line selection on `TextBuf` ([text_box.blood](../../packages/ui/src/text_box.blood)):** Add `anchor: u64` (serialized in `SavedText` with default `= cursor` for backwards-compatible `HotState`/JSON loads), `select`, `select_all`, `selection() -> Option<(u64, u64)>`, `selected_text() -> str`, `cut() -> str`, Shift+navigation, `Ctrl+A`/`Cmd+A`, and replace-selection-on-insert. Together with `begin_writing`, any game or tool can compose a custom search bar with Clear button in ~15 lines using ordinary `v.button` and `Input.bind_keys`—eliminating `View.search`, `SearchShortcut`, and `FocusEntry.erases`.
3. **Remembered previous-frame size (`View.last_size`):** `View.last_size(id: u64) -> Option<core.V2>` opts a node into recording its laid-out `(w, h)` into `Context.sizes` during `emit_view` (zero cost for non-opted nodes, zero steady-state allocations). Eliminates the empty-`v.canvas` hack used by both `table.blood` and `multiline.blood`.
4. **Explicit pointer-only hit targets (`pointer_only: bool`):** Add an explicit `pointer_only: bool = false` field to `FocusEntry<Msg>` and a public `View.pointer_handle(key, cfg, track_cfg, on_drag)` (or `pointer_only` flag on custom drag parts) so resize grips and splitters accept hover/drag for seat 0 without ever entering keyboard/gamepad focus, while remaining visible and explicit to `dump_tree` (`pointer_only: true`), `mouse_on_item`, and `ui_probe` (preventing the PR #11 click-through bug by construction).
5. **Fixed-height virtual list (`View.virtual_list`):**
   - `ListSpec { count: u64, row_h: f32, beyond: u32 = 8 }`, `ListWindow { first, end, from, to }`, and compact `HotState`-serializable `ListState { pub scroll: ScrollState, seat_keys: [u64; 4], seat_rows: [u64; 4], seat_parts: [u32; 4], reveal: Option<u64>, asks: Vec<ListAsk> }` (no unbounded `Vec<ListSpot>` in `HotState`).
   - Signature takes **two** caller callbacks: `key_of: u64 -> u64` and `find_row: u64 -> Option<u64>` (so callers backed by a `Pool`, `Map`, or sorted index resolve a moved/deleted focused row in **O(1)** rather than O(N) scanning 100,000 rows; small callers can scan a bounded slice).
   - Clamps `v.scrolled().y` to `0 .. max(0, count * row_h - area.h)` before selecting `first..end` and `from..to`, declares a sentinel extent pane, materializes each focused seat's row + immediate up/down neighbors (bounded to at most `4 * (2 * MAX_SKIP + 1)` extra rows, eliminating the 81-branch `list_ahead` explosion and `expect_moves`), and sets `focus_override` between adjacent focusable rows.
   - **No `View.take_wheel`:** normal wheel notches (60 px) are absorbed by `beyond` (default 8 rows), keeping finished frames strictly immutable.
   - Migrate [packages/edit/src/outliner.blood](../../packages/edit/src/outliner.blood) onto `View.virtual_list` as a real-consumer proof.

### 4. Viewport-Clamped Popups & Tooltips (`packages/ui`)

- **Pure geometry helper:** `ui.place_popup(target: core.Rect, size: core.V2, bounds: core.Rect, side: PopupSide, gap: f32) -> (core.V2, PopupSide)` — pure Ring 1 math that tries preferred side, opposite side, orthogonal sides, then max-room side, and clamps within `bounds` (respecting `safe`). Reusable by tooltips, context menus, and `deck` popovers.
- **Isolated overlay tooltip pass (`View.tooltip_target` + `TooltipHost.draw`):**
  - `View.tooltip_target(key, mut tips, hint, from)` marks targets during declaration (also recording pane seat masks on `.Pane` nodes or resolving them cleanly so panes do not emit `ui.tooltip_pane` errors).
  - After `finish_draws`, `tips.draw(v, nav, now, spec) { mut tip_v, hint => ... }` reads the finished view immutably (checking hover/focus, `SimTime` delay, press dismissal, and bounded 9-point corner/center visibility through clips/masks via `is_under`—replacing the 4,096-triangle Sutherland-Hodgman clipper), lays out the tooltip body in a **dedicated reusable scratch `View<()>`** inheriting `v.ctx`'s `fonts`/`mono`/`look`/`time`/`reduced_motion`, and appends its `DrawList` onto `v.ctx.draws` via `DrawList.append` (zero mutation of `v.ctx.nodes`/`spaces`/`clips`, zero re-running of `resolve`, zero steady-state allocations).
  - Exposes `tips.active_dump(seat) -> Option<TooltipDump>` (`target_id`, `rect`, `side`, `nodes`) for observability without mutating `v.ctx.nodes`.

### 5. Optional Composite Controls (`packages/ui_kit`)

Create a new Ring 1 optional package `packages/ui_kit` (`caps: []`, zero FFI; depends on `core`, `platform`, `text`, `time`, `ui`) for heavier controls that only some games and tools need:

- **Columnar Table (`ui_kit.table`, `ui_kit.table_cell`, `ui_kit.table_body`, `TableColumn`, `TableState`, `TableGrid`):**
  - Pure width solver (`TableGrid.solve(columns, room, gap)`) usable standalone without the widget.
  - Sortable headings emit caller's `Msg` (`Msg: Copy` only—no `std.Storable` bound).
  - Mouse-resizable column grips built strictly on `packages/ui`'s explicit `pointer_only` handle primitive and `View.last_size` (zero dummy canvases, zero private `focus.blood` hacks).
  - Composes cleanly with `View.virtual_list` inside `table_body`.
- **Rich Prose Viewer (`ui_kit.prose`, `ProseState`):**
  - Renders `text.TextLayout` with `{link:<id>}...{/link}` underlines, focus highlight, and drag selection inside a scroll container, using `TextLayout.hit_test` and `TextLayout.span_rects` from `packages/text`.
  - Emits typed caller `Msg` via `on_link: text.NameId -> Msg` (and optional `on_select: Msg`) through normal `v.finish_draws(seats, mut msgs)` dispatch—eliminating `read_prose`'s side-channel `Vec<ProseEvent>` and manual `events.clear()`.
- **Multiline Text Editor (`ui_kit.text_area`, `TextArea`) — `deferred`:**
  - Not built until a real game or `packages/edit` consumer requires it. When built, must: (a) virtualize visible lines rather than creating O(N) nodes per frame; (b) keep undo history out of `HotState` by default (opt-in snapshot helper if a caller wants undo across reloads); (c) route clicks cleanly without magic sentinels in `Writing.click.u`; and (d) specify soft-wrap vs. horizontal-scroll mode and clipboard shortcuts explicitly.

### 6. Dev-Only Headless UI Probe (`packages/ui_probe`)

Keep production ship binaries free of test automation (Hard Invariant 7) while making headless semantic UI testing first-class:

- **Small read-only query seam in `packages/ui` (~80 LOC):**
  - `View.hit_at(p: core.V2) -> Option<HitInfo { id, node, part, pointer_only }>` (exact single source of truth shared with `mouse_on_item` and `is_inside_clip`).
  - `View.step_target(from_id: u64, dir: Dir, seat: u32) -> Option<u64>` (exact single source of truth shared with `use_pad`, respecting `holds`, `focus_override`, `alone`, dialogs, and `pointer_only`).
  - `View.node_query(idx: u64, seat: u32) -> NodeState` (returns `id`, `parent`, `kind`, `screen`, `shown`, `clip_masked`, `moving`, `focusable`, `focused`, `pointer_only`, `block_reason`, `text_overflow`, `text_truncated`, `editing_owner`).
  - `View.is_finished() -> bool` and `View.mask_buffers_valid(node_idx: u64) -> bool`.
  - These queries allocate nothing (`@budget(max_heap_allocs: 0)`), mutate nothing, and are also directly useful to `packages/edit` and `packages/deck`.
- **Dev-only `packages/ui_probe` (added to `dev_in_ship` in [build.blood](../../packages/cli/src/build.blood) and `AGENTS.md`):**
  - Implements `ProbeQuery { id, name, role, within, seat, keyboard }`, `ProbeFound`, `ProbeStep`, `ui_probe.find(v, query)`, `ui_probe.find_all(v, query, mut out)`, `ui_probe.click(v, query, part, allow_partial) -> SeatNav`, `ui_probe.step(v, query, allow_partial) -> ProbeStep`, and `ui_probe.id(keys)`.
  - Uses `View.hit_at` for 25-point occlusion verification (automatically respecting `pointer_only` handles and stencil masks!) and `View.step_target` for BFS shortest-path pad navigation.
  - Emits structured `core.Diagnostic` refusals (`ui.probe_none`, `ui.probe_several`, `ui.probe_covered`, `ui.probe_dialog`, `ui.probe_moving`, `ui.probe_no_draws`, `ui.probe_no_way`, etc.) without leaking user-entered text into diagnostics.

### 7. Rejected / Kept in Application Code

- **`View.search` and `FocusEntry.erases` (PR #5):** Composed trivially in ~15 lines from `text_input` + `begin_writing` + `TextBuf` selection + ordinary `v.button` + `Input.bind_keys` without polluting `FocusEntry` or hardcoding keycodes in `ui`.
- **`TypeSpec` (104-byte `Copy` struct) and `HeadingLevel` (PR #3):** Replaced by `Style.tabular_digits` + `Style.scaled(k)` over `ThemeTokens.text(role, fonts)`.
- **`View.take_wheel` (PR #8):** Rejected to preserve post-finish frame immutability; normal wheel steps are covered by `ListSpec.beyond`.
- **`ProseLink.find(layout, id, "english substring")` (PR #6):** Replaced by `{link:<id>}...{/link}` in `packages/text`.
- **4,096-triangle Sutherland-Hodgman mask clipper in `tooltip.blood` (PR #7):** Replaced by bounded 9-point `is_under` visibility sampling.

### 8. Compliance with `AGENTS.md` Hard Invariants

- **Game-agnostic (Invariant 1):** Zero game-specific concepts; `ui_kit.text_area` deferred until a real consumer requires it.
- **Three-Ring Isolation (Invariant 2):** `text`, `ui`, `ui_kit`, and `ui_probe` are all Ring 1 (`caps: []`, zero FFI).
- **Postel's Law (Invariant 3):** Invalid widths, negative row heights, invalid seats, unknown column keys, and broken `{link:...}` markup emit structured `core.Diagnostic` with `code`, `path`, `expected`, `actual`, `did_you_mean`, and `fix`; no `NaN` propagation.
- **Zero-allocation steady state (Invariant 4):** Every runtime path in `packages/text`, `packages/ui`, and `packages/ui_kit` (`label`, `tabular_digits`, `virtual_list`, `tooltip`, `table`, `prose`) is verified natively under `@budget(max_heap_allocs: 0)` in warmed test loops.
- **Dual-parity authoring (Invariant 5):** `FontToken.tabular_digits` round-trips cleanly in `.theme.toml`; `{link:<id>}` round-trips in `text.parse` / `to_markup` and locale TOML files.
- **Observability (Invariant 6):** `dump_tree` includes `Label` truncation state, `pointer_only` flags, and `TooltipHost.active_dump`; `ui_probe` gives tests and agents structured semantic inspection.
- **Ship vs. Dev isolation (Invariant 7):** `packages/ui_probe` is enforced in `dev_in_ship` and never links into `app/`.

## Rollout

| Slice | Scope / files | Needs | Acceptance proof | State |
| --- | --- | --- | --- | --- |
| 1 | Post-finish shaped hit-testing fix (`packages/ui/src/{canvas,emit,focus,view}.blood`) + `clip_hits_tests.blood` | — | Regression tests pass in both `finish` and `finish_draws` modes across nested/transformed masks, cleared draw lists, and next-frame boundaries; `@budget(max_heap_allocs: 0)` native test | planned |
| 2 | Shared text helpers + `{link:<id>}` + `TextLayout` hit-testing (`packages/text/src/{markup,layout,locale}.blood`); `Style.tabular_digits`, `FontToken.tabular_digits` (`theme_toml.blood`), `Style.scaled`, `View.label`/`fit_text`/`layout_label`/`measure_text` (`packages/ui`) | 1 | CJK/Kinsoku/grapheme parity tests between `text` and `ui.label`; `.theme.toml` round-trip for `tabular_digits`; locale parity check catches mismatched `{link:...}` in `sausage check`; native `@budget(max_heap_allocs: 0)` on wrapped labels and tabular numbers; `blood lint` reports zero `large_copy_struct` warnings | planned |
| 3 | Core primitives: `View.begin_writing`, `TextBuf` selection (`anchor`, `Ctrl+A`, `Shift+arrows`, `cut`), `View.last_size`, explicit `pointer_only` hit targets, `View.virtual_list` (O(1) `find_row`, bounded per-seat focus); migrate `packages/edit/src/outliner.blood` | 1 | `begin_writing` + `TextBuf` selection tests (including hot-reload/JSON round-trip from pre-selection saves); `virtual_list` 100k-row deletion/reorder/shrink/4-seat/dialog-return tests with O(1) lookup call-count assertions; `packages/edit` outliner tests pass on `virtual_list`; native `@budget(max_heap_allocs: 0)` | planned |
| 4 | Pure `ui.place_popup` + isolated overlay `TooltipHost` (`packages/ui/src/tooltip.blood`); read-only query seam (`hit_at`, `step_target`, `node_query`) + dev-only `packages/ui_probe` wired into `dev_in_ship` (`packages/cli/src/build.blood`, `AGENTS.md`) | 1, 2, 3 | Tooltip tests verify zero mutation of `ctx.nodes`/`spaces`/`clips`, safe-area clamping, multi-seat delay/dismissal, and native `@budget(max_heap_allocs: 0)`; `ui_probe` tests cover ambiguous names, dialogs, masks, `pointer_only` occlusion, moving glides, and BFS `step`; `sausage check` rejects `ui_probe` in `app/` (`check.ship_imports_dev`) | planned |
| 5 | Optional `packages/ui_kit`: columnar `table` (width solver, sort messages, `pointer_only` resize grips, `table_body` + `virtual_list` composition) and rich `prose` viewer (`{link:<id>}` activation via `Msg`, selection, keyboard link stepping) | 2, 3, 4 | Table resize/sort/clip/horizontal-scroll + virtual-list composition tests and `prose` link/selection/i18n/mask tests, exercised via `ui_probe` with native `@budget(max_heap_allocs: 0)`; `sausage sync` stages `ui_kit` only for games that depend on it | planned |
| 6 | Optional `ui_kit.text_area` (virtualized multiline editor with opt-in undo snapshot, soft-wrap/code mode, and clean click/clipboard routing) | 3, 5, real consumer | Virtualized 10k-line scroll/edit/undo tests under `@budget(max_heap_allocs: 0)` and real-window desktop/IME verification | deferred |

## Alternatives considered

- **Accept all 10 PRs from Issue #8 directly into `packages/ui`:** Fastest short-term path (423 VM tests already pass), but nearly doubles `packages/ui`, ships 675 LOC of test automation in production binaries, duplicates text breaking and tabular glyph emission across two packages, introduces a `large_copy_struct` lint warning, embeds dummy-canvas and `focus_idx == -1` hacks, breaks i18n on rich-text links, and introduces `take_wheel` post-finish mutation hazards.
- **Keep everything except PR #1 (`clip_hits`) in application code:** Preserves a minimal `packages/ui`, but forces `packages/edit`, `packages/deck`, `options_ui`, and every game to keep duplicating virtual-list scrolling (`outliner.blood`), label truncation (`cut_end`), tooltip viewport clamping, tabular-digit alignment, and brittle coordinate-based UI tests.
- **Put `ui_probe` inside `packages/observe`:** `packages/observe` is a Ring 1 package that games can link for Game Tape (`Core Spine` in ADR 0074) and does not currently depend on `packages/ui`. Making `observe` depend on `ui` would pull `ui` into headless/sim-only tools and still allow `ui_probe` into ship builds; a dedicated dev-only `packages/ui_probe` keeps dependency graphs clean and lets `dev_in_ship` block it automatically.

## Limits & risks

- **Pre-mortem — `ui.View` query seam leaks internals or drifts:** If `ui_probe` accesses `ui` via a too-wide public struct, `packages/ui` internals freeze; if too narrow, `ui_probe` re-implements hit/focus math and drifts (as PR #10 drifted from PR #9's `pointer_only` handles). *Mitigation:* expose exactly three behavioral queries (`hit_at`, `step_target`, `node_query`) backed directly by `focus.blood`'s private functions, and test `ui_probe` against every control kind including `pointer_only` grips.
- **Pre-mortem — Tooltip scratch `View<()>` allocates on first show or drifts from main stage scaling:** If a tooltip creates a fresh `View<()>` per frame, it violates `@budget(max_heap_allocs: 0)`; if it forgets the target's stage scale, tooltips render tiny on 4K displays. *Mitigation:* `TooltipHost` owns a pre-allocated scratch `View<()>` reused across frames, inherits `v.ctx.fonts`/`mono`/`look`/`time`/`reduced_motion` without cloning font tables (borrowing `view` or sharing font metrics), and applies the target node's stage scale factor.
- **Pre-mortem — Dropping `View.take_wheel` causes 1-frame blank flash on extreme mouse-wheel flicks:** A single huge scroll delta (> 8 rows = 192–256 px) in one frame could briefly show empty space at the edge of a `virtual_list` until the next frame. *Mitigation:* `beyond` is configurable up to 64 rows; if a real desktop test shows visible flash on high-speed trackpads, add a declarative wheel-hint input to `View.begin` (applying wheel deltas to `ScrollState` cleanly *during* `begin`, never mutating the finished frame).
- **Pre-mortem — `View.label` single-node `.Label` breaks existing `dump_tree` expectations or multi-line alignment:** Single-node `.Label` must still honor `Box.align` (left/center/right per line) and clip culling cleanly in `emit_own`. *Mitigation:* verify multi-line alignment and clip culling against CPU/GPU pixel proofs in Slice 2.
- **Desktop / GPU / IME gap:** Issue #8's prototype ran only in the Blood 0.0.25 VM with synthetic fonts and zero GPU/desktop/allocation checks. Real-window verification (high-DPI scaling, trackpad inertia wheel, clipboard copy/paste, GPU glyph rendering, and native `@budget(max_heap_allocs: 0)`) is required before closing Slices 1–5.

## As built
