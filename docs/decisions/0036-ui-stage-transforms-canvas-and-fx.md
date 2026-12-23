# ADR 0036: 2D UI Stage, Affine Transforms, Clipping, Vector Canvas, and `ui_fx` Shaders

- **Date:** 2026-12-23
- **Status:** Accepted
- **Refines:** [ADR 0003](0003-two-tier-gpu-and-renderer.md), [ADR 0007](0007-gpu-and-render-as-built.md), [ADR 0015](0015-rich-text-prompts-and-i18n.md), [ADR 0035](0035-wgsl-shaders.md)
- **Builds on:** [ADR 0014](0014-game-options.md), [ADR 0018](0018-unified-time-timelines-and-feel.md)

## Context

`packages/ui` currently renders axis-aligned, rounded, optionally textured `platform.UiQuad` boxes (`Row`, `Col`, `Overlay`, `AnchorBox`, `PinBox`, `Rect`, `Bar`, `Text`, `Button`), while `packages/render` draws all `UiQuad`s in one pass and all MSDF `GlyphQuad`s over them in a separate pass ([ADR 0015](0015-rich-text-prompts-and-i18n.md)).

Stylized game interfaces, HUDs, motion graphics, multi-theme menus, and broadcast-style overlays routinely need capabilities that axis-aligned boxes and split text/quad passes cannot express cleanly:
1. **Virtual design-space scaling:** authoring layouts in a fixed logical canvas (e.g., `1920×1080` or `1280×720`) that scales uniformly into any window size or split-screen pane with accurate pointer unprojection.
2. **2D affine transforms:** rotation, scale-around-pivot pop animations, and **2D shear/skew** (slanted panels, tilted cards, angled banners) applied consistently to geometry, text, and hit-testing.
3. **2D vector primitives:** arbitrary polygons (with per-vertex color gradients, stars, radar/rating polygons, starbursts), anti-aliased polylines/curves (with partial `0..1` animated stroke reveal), circles/arcs/rings (radial timers), and first-class hard drop shadows + inside/outside borders.
4. **Clipping and arbitrary shape masks:** scissor clipping for scroll containers and tables (`platform.DrawCall.clip` already exists in `packages/platform/src/gpu.blood`), plus arbitrary/slanted stencil masks for screen wipes, cropped vector marks, and circular portraits.
5. **Custom 2D surface shaders (`ui_fx.part.saus.wgsl`):** procedural animated backgrounds, paper/chalk grain, foil sweeps, and glows—matching the WGSL shader pattern of `surface.part.saus.wgsl` and `text_fx.part.saus.wgsl` ([ADR 0035](0035-wgsl-shaders.md)).
6. **True interleaved z-order:** when stacked cards or animated overlays layer `panel → vector art → MSDF text → additive gloss sweep → next card`, quads, vector meshes, and glyphs must share one ordered 2D draw stream rather than forcing all glyphs on top of all quads.

## Decision

### 1. Unified Ordered 2D Draw Stream (`platform` + `packages/render`)

Replace the split "all `UiQuad`s, then all `GlyphQuad`s" model with a lightweight, zero-allocation **ordered 2D draw list** (`platform.UiDrawList` / `set_ui_draws`) that interleaves four primitive streams and two clip commands in exact submission order:

```blood
@repr(C, u32) @derive(Copy, Eq, std.Json)
pub enum UiBlend { Alpha, Premultiplied, Additive, Multiply }

@repr(C, u32) @derive(Copy, Eq, std.Json)
pub enum UiCmdKind {
    QuadBatch      // range into UiQuad2 slice (affine-transformed rounded/shadowed/ui_fx quads)
    PolyBatch      // range into UiVert2 + u32 index slices (2D vector canvas triangles)
    GlyphBatch     // range into GlyphQuad slice (MSDF text + inline icons)
    SetScissor     // pixel rect [x, y, w, h]; all-zero restores full target/pane
    PushMask       // draws following PolyBatch/QuadBatch into 8-bit stencil, incrementing mask depth
    PopMask        // decrements stencil mask depth (clearing stencil band cleanly)
}

@repr(C) @derive(Copy)
pub struct UiCmd {
    pub kind: UiCmdKind = .QuadBatch
    pub first: u32 = 0u32
    pub count: u32 = 0u32
    pub tex: u32 = 0u32
    pub tex_1: u32 = 0u32
    pub fx: u32 = 0u32          // UiFxId or TextFxId (0 = built-in)
    pub blend: UiBlend = .Premultiplied
    pub clip: [u32; 4] = [0u32; 4]
}
```

- **Backwards compatibility:** Existing `Render.render_frame(..., ui_quads)` and `set_frame_extras(..., glyph_quads)` continue to work unchanged (the renderer converts non-empty legacy slices into trailing `QuadBatch` and `GlyphBatch` commands when no explicit `UiCmd` stream is provided).
- **Adjacent batch coalescing:** `packages/ui` emits commands directly into pre-allocated flat `Vec` arenas; `packages/render` merges consecutive draws that share kind, texture(s), effect, blend mode, and clip state into single GPU draw calls.
- **Zero-allocation steady state:** Arena buffers are cleared and reused every frame (`@budget(max_heap_allocs: 0)`).

### 2. Virtual Design-Space `Stage` Container (`packages/ui`)

Add a `Stage` container to `packages/ui`:

```blood
@derive(Copy, Eq, std.Json)
pub enum StageFit { Fit, Cover }

@derive(Copy, Eq, std.Json)
pub struct StageSpec {
    pub design_w: f32 = 1920.0f32
    pub design_h: f32 = 1080.0f32
    pub fit: StageFit = .Fit
    pub safe: Insets = Insets {}
}
```

- `v.stage(key, spec) { ... }` maps child layout coordinates in `[0..design_w] × [0..design_h]` onto the active viewport/pane using uniform aspect-preserving scale (`Fit` letterboxes cleanly; `Cover` fills the pane), applying safe-area insets in design units.
- Pointer coordinates (`SeatNav.mouse_x/y`) are automatically unprojected through the inverse stage transform so hit-testing works identically at `1280×720`, `1920×1080`, `2560×1440`, ultrawide, and 4-way split-screen panes.

### 3. 2D Affine Transform Stack (`Transform2D`)

Introduce a value-type `core.Transform2D` (or `ui.Transform2D`, 6 floats `[a, b, c, d, tx, ty]`, `@repr(C) @derive(Copy, Eq, std.Json, bind.Pack, core.HotState)`):
- Constructors & composition: `identity()`, `translate(x, y)`, `rotate_deg(deg)`, `scale(sx, sy)`, `skew_deg(sx_deg, sy_deg)`, `around_pivot(pivot, inner)`, `mul(other)`, and `inverse() -> Option<Transform2D>`.
- `v.transform(key, xform, pivot_norm) { ... }` pushes a transform onto the UI stack:
  - **Quads (`UiQuad2`)** carry their 2D affine basis (or pre-transformed 4 corners + local rect/UV) so rounded corners, borders, and drop shadows remain crisp under rotation and shear.
  - **Glyphs (`GlyphQuad`)** compose cleanly with the active `Transform2D` (extending ADR 0015's per-glyph `rot_rad`/`skew_x`).
  - **Vector Canvas (`ui.Canvas`)** transforms generated vertices through the active matrix.
  - **Hit-testing** transforms the pointer through `world_to_local = xform.inverse()`, so clicking a slanted or rotated button hits the exact visual shape.

### 4. Zero-Alloc 2D Vector Canvas (`ui.Canvas`)

Composable inside any UI slot via `v.canvas(key, box) { mut c => ... }`, tessellating directly into the frame's pre-allocated `UiVert2` (`pos: [f32; 2], uv: [f32; 2], color: [f32; 4]`) and `u32` index arenas:
- **Filled polygons:** convex and concave polygons (deterministic ear-clipping triangulator for concave shapes, fan for convex) with flat or per-vertex colors (supporting 2-corner/4-corner gradients, stars, hexagons, arrows, starbursts).
- **Anti-aliased polylines & curves:** variable-width stroked paths with `Miter` (clamped miter limit), `Bevel`, or `Round` joins; `Butt` or `Round` caps; optional dash intervals; and **`progress: f32` (`0.0..1.0`)** partial arc-length stroke reveal for animated hand-drawn strokes and route diagrams. 1 px feather fringe provides smooth anti-aliasing even without MSAA.
- **Circles, discs, rings & radial sweep arcs:** filled discs, stroked rings, and `[start_angle..end_angle]` wedges/arcs for circular timers and gauges.
- **First-class drop shadow & border placement on `Style`:** add `shadow_offset: core.V2`, `shadow_color: Color`, `shadow_spread: f32`, and `border_mode: Inside | Center | Outside` to `ui.Style` so stylized sticker/card surfaces do not hand-emit three stacked quads.

### 5. Scissor Clipping, Scroll Containers, and Stencil Shape Masks

- **Scissor clipping:** `v.clip_rect(key, box) { ... }` and `v.scroll(key, box, mut scroll_state) { ... }` intersect the active pixel scissor rect (accounting for `Stage` transform) and emit `UiCmdKind.SetScissor`, routed directly to `platform.DrawCall.clip`.
- **Stencil shape masks:** `v.clip_shape(key, box, |mut mask| { ... }) { ... }` emits `PushMask` → mask geometry (`PolyBatch`/`QuadBatch`) → clipped children → `PopMask`.
  - Extend `platform.PixelFormat` with `Depth24Stencil8` (or `Stencil8` dedicated 2D mask attachment for the UI pass) and add compact stencil test/op fields to `platform.PipelineDesc` in `packages/platform/src/gpu.blood` and `packages/sdl3/csrc/gpu.c`.
  - Supports nested mask stack up to depth 8 (increment on push, compare `== depth`, decrement on pop), enabling slanted full-screen curtain wipes, angled logo crops, and circular portrait masks with zero extra render targets.

### 6. Custom 2D UI Surface Shaders (`shaders/ui_fx.part.saus.wgsl`)

Mirror `shaders/surface.part.saus.wgsl` and `shaders/text_fx.part.saus.wgsl` under [ADR 0035](0035-wgsl-shaders.md):

```wgsl
// shaders/ui_fx.part.saus.wgsl
struct UiFxParams {
    p0: vec4f,         // custom floats 0..3
    p1: vec4f,         // custom floats 4..7
    time: f32,
    reduced_motion: u32,
    tex0_is_linear: u32,
    tex1_is_linear: u32,
}
struct UiFrag {
    @location(0) local: vec2f,      // design/px offset from quad center
    @location(1) uv: vec2f,         // [0..1] across quad or UV sub-rect
    @location(2) @interpolate(flat) half_size: vec2f,
    @location(3) @interpolate(flat) color: vec4f,
    @location(4) @interpolate(flat) shape: vec2f, // border_px, radius
}
@slot(0) var<uniform> ui_fx: UiFxParams;
@slot(0) var tex_0: texture_2d<f32>;
@slot(0) var smp_0: sampler;
@slot(1) var tex_1: texture_2d<f32>;
@slot(1) var smp_1: sampler;
```

- **Cooking & hot-reload:** Any `.saus.wgsl` in `assets/` that includes `"ui_fx"` is automatically validated by `packages/cook` (refusing multi-kind includes with `shader.two_kinds`), registered via `platform.Render.add_ui_fx` / `reload_ui_fx` / `release_ui_fx`, and hot-reloaded in place under `sausage dev`.
- **Blend modes:** Each `UiFx` compiles pipelines for `Premultiplied`, `Additive`, and `Multiply` (or lazily creates on first use), and automatically forwards the user's `reduced_motion` accessibility flag from [ADR 0014](0014-game-options.md).
- Attachable to any `ui` box, `image`, or `ui.Canvas` batch.

### 7. Standard Controls and Token-Driven Themes (`packages/ui`)

- **Controls:**
  - `v.image(key, box, tex, ImageSpec { uv, tint, fit: Stretch | Fit | Cover | NineSlice(Insets), fx })`
  - `v.stepper(key, label, value_text, on_prev, on_next)` (left/right choice selector for gamepad + mouse)
  - `v.slider(key, label, value_01, step, on_change)`
  - `v.toggle(key, label, checked, on_toggle)`
  - `v.tabs(key, labels, active_idx, on_select)`
  - `v.grid(key, cols, box) { ... }` (uniform column grid / table)
  - `v.scroll(key, box, mut offset) { ... }` (mouse wheel + focus auto-scroll-into-view)
  - `v.text_input(key, box, mut text_buf, opts)` (reads `InputFrame.text_utf8` and `KeyEvent` from [ADR 0033](0033-sdl3-input-and-os-wrappers.md))
- **Focus & visibility hygiene:** Conditional UI elements that are omitted simply do not register in `focus_items`; `v.focus_override(id, dir, target_id)` allows explicit neighbor overrides when spatial heuristics are ambiguous.
- **Hot-reloadable Theme Tokens (`.theme.toml`):** Dual-parity `ui.ThemeTokens` struct (named color roles, font roles, radii, outline widths, shadow offsets, motion curve durations) constructible in Blood code or loaded from `.theme.toml` via [ADR 0043](0043-show-and-data-assets.md)'s `Data` asset kind with Postel diagnostics (`theme.unknown_token`, `did_you_mean`) and Tier-0 reload in `sausage dev`.

### 8. Observability

- `ui.dump_tree()` includes stage-space and screen-space bounding boxes, active `Transform2D`, scissor/mask depth, `ui_fx` id, and per-seat focus/hover state as canonical JSON.
- `ui.emit_debug_overlay()` draws transformed widget outlines (respecting skew/rotation), clip rect borders, and seat focus badges.

## Consequences

- `packages/ui` and `packages/render` support arbitrary stylized 2D design systems (cartoon slanted stickers, hand-drawn vector strokes, metallic shader effects, broadcast wipes, multi-pane HUDs) with zero external UI middleware.
- Interleaved `UiCmd` batching preserves exact painter's order across quads, vector meshes, MSDF text, and custom `ui_fx` passes while keeping draw call counts low via run coalescing.
- `packages/gpu` and `packages/sdl3/csrc/gpu.c` gain minimal 8-bit stencil support for 2D masks (reusable later by 3D rendering effects if needed).

## Checks

- `packages/ui` unit tests:
  - `Stage` `Fit`/`Cover` math and pointer unprojection across `16:9`, `16:10`, `21:9`, and split-screen rects.
  - `Transform2D` composition, inversion, and hit-testing on rotated/skewed buttons (including degenerate singular-matrix guard with zero `NaN`).
  - `ui.Canvas` triangulation (convex + concave polygons), polyline join/cap/progress `0..1` tessellation, radial arcs, and `@budget(max_heap_allocs: 0)` on a complex 200-widget + vector-canvas frame.
  - All new widgets (`image`, `stepper`, `slider`, `toggle`, `tabs`, `grid`, `scroll`, `text_input`) with 4-seat focus navigation.
- `packages/render` & `packages/cook` tests:
  - Interleaved `Quad → Poly → Glyph → Additive ui_fx → Quad` golden PNG proof verifying exact z-order, scissor clipping, and nested slanted stencil masking.
  - `ui_fx.part.saus.wgsl` compile, invalid-interface diagnostic (`shader.interface`, `shader.two_kinds`), and live reload under `examples/dev_proof`.

## Limits

- **No arbitrary vector SVG runtime parser in `packages/ui`.** Complex vector illustrations are cooked into icon/texture atlases ([ADR 0044](0044-icon-sheets-turntables-and-baked-portraits.md)); `ui.Canvas` targets procedural and dynamic 2D geometry (polygons, polylines, arcs, charts, strokes, wipes).
- **No GPU blur/backdrop-filter pass in v1.** Frosted glass / multi-pass Kawase blur behind UI panels is deferred until a game needs it (`ui_fx` can sample an already-captured `TextureId` from `Render.render_to` when needed).
- **Stencil mask nesting capped at depth 8.** Deeper nesting emits a `ui.mask_overflow` diagnostic and skips the excess mask cleanly.
