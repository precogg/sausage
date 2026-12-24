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

*As built.* `platform.Render.set_ui_draws(cmds, quads, verts, indices, glyphs)` gives the next frame an **ordered 2D draw list**: each command draws over the ones before it. The types are in `packages/platform/src/ui_draw.blood`:

```blood
pub enum UiBlend { Alpha, Additive, Multiply }

pub enum UiCmdKind {
    Quads      // count of the UiQuad2, from first: boxes with a transform, round corners, a border and a hard shadow
    Triangles  // count of the indices, from first: canvas geometry of UiVert2, already in px of the target
    Glyphs     // count of the GlyphQuad, from first; their own tex and fx are used
    Clip       // nothing is drawn outside clip from here on; all zero is the whole target
    PushMask   // the next count commands are a shape; what follows is drawn only inside it
    PopMask
}

pub struct UiCmd {
    kind, first, count, tex,
    tex_1, fx,                      // only for a UI effect
    blend, clip,
    params: [f32; 8], time, reduced_motion,   // only for a UI effect, and each command has its own
}
```

- **Where it is drawn.** Over the frame's own `ui_quads` and `set_frame_extras` glyphs, which work as before, and under the layers of the dev overlay. On the screen and in `render_to` alike. The list belongs to the next frame only, whether that is drawn or refused.
- **Colors** are sRGB with straight alpha, and shaders give back colors that are multiplied by their alpha. So `UiBlend` needs no `Premultiplied`: `Alpha` is that. `Additive` adds the color times its alpha, and `Multiply` darkens by it; where alpha is 0, none of them changes anything.
- **A clip replaces the one before it.** Who makes the list keeps the stack. The renderer cuts each to the target, for a clip that reaches beyond it is an error of the GPU; what is wholly outside is not drawn, and that is no fault. The clip goes to `DrawCall.clip`, and holds for the shape of a mask too.
- **Fewer calls.** Neighbours that agree in kind, textures, effect, its numbers, blend, clip and mask become one draw call, also when their quads or indices are not next to each other in the lists. `Stats` has `ui_cmds`, `ui_masks`, `ui_runs` (the draw calls), `ui_quads`, `ui_triangles` and `skipped_ui_cmds`.
- **Quads are drawn as they are given,** each as one instance with its transform; the vertex shader places it, and a little more for the smooth edge. The fragment shader measures how many px of the box make one of the screen (`dpdx`, `dpdy`), so corners, borders and shadows have an edge one pixel wide however the box is turned, slanted or pulled. A square box that is not turned has hard edges instead, on the same rule as the GPU's own: half see-through neighbours show no seam and no double line. Borders are inside, around or outside of the edge, and a see-through one shows no fill under it.
- **Broken input** never reaches the GPU. A command with a value that is no number, a range past the end, a count that makes no whole triangles, an index without a vertex, or a texture or effect that is not there is left out whole and counted in `skipped_ui_cmds`. The first one of a frame is told in `last_error`, with its number in `path`: `ui_draw.bad_range`, `not_finite`, `unknown_texture`, `unknown_fx`, `bad_glyph`, `bad_count`, `bad_index`, and for masks `mask_depth`, `nested_shape` and `no_mask`.
- **No allocation** in the steady state: the lists are copied into vectors that keep their room (`@budget(max_heap_allocs: 0)`).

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

- **Scissor clipping:** `v.clip_rect(key, box) { ... }` and `v.scroll(key, box, mut scroll_state) { ... }` intersect the active pixel scissor rect (accounting for `Stage` transform) and emit `UiCmdKind.Clip`, routed directly to `platform.DrawCall.clip`.
- **Stencil shape masks:** `v.clip_shape(key, box, |mut mask| { ... }) { ... }` emits `PushMask` → the shape → clipped children → `PopMask`.

*As built in the renderer:*

- `PushMask` has `count`: the commands after it that are its shape. They can be quads, triangles and glyphs, with clips between them. They are not seen, their blend and effect do not count, and a pixel belongs to the shape where what would be drawn there is at least half opaque: round corners, the holes of a picture and the outline of a glyph all cut. Shapes that overlap are one shape. A mask in the shape of another is refused.
- `platform.PixelFormat.DepthStencil` is D24S8 or D32FS8, whichever SDL_GPU says that the device has; Vulkan promises one of the two. `PipelineDesc.stencil` is `Off`, `Inside`, `Push` or `Pop`, and `DrawCall.stencil_ref` is what each compares with: `Push` counts up where the stencil equals it, `Inside` draws there, and `Pop` counts down again with one triangle over the whole target. So the stencil never has to be cleared between masks.
- **Only a frame with a mask pays.** Its list is drawn in a pass of its own, `ui`, with a stencil that is thrown away after it. All other frames draw the list at the end of the `output` pass and have no stencil.
- Masks nest to depth 8 (`platform.UI_MASK_DEPTH`). The ninth is left out with its shape, its `PopMask` is matched to it, and what it holds is drawn inside the eight. A mask without a `PopMask` ends with the frame.

### 6. Custom 2D UI Surface Shaders (`shaders/ui_fx.part.saus.wgsl`)

*As built.* A UI effect is a fragment shader over `shaders/ui_fx.part.saus.wgsl`, as a surface is over `surface` and a text effect over `text_fx` ([ADR 0035](0035-wgsl-shaders.md)):

```wgsl
#include "ui_fx"

@fragment fn main(f: UiFrag) -> @location(0) vec4f {
    let shine = saturate(1.0 - abs(f.corner.x - fract(ui_fx.time)) * 8.0);
    return dress(f, vec4f(ui_fx.p0.rgb, shine));
}
```

```wgsl
struct UiFxParams { p0: vec4f, p1: vec4f, time: f32, reduced_motion: u32, tex_0_is_linear: u32, tex_1_is_linear: u32 }
struct UiFrag {
    local: vec2f,     // px from the middle of the box, before its transform; on a triangle px of the target
    corner: vec2f,    // 0 to 1 across the box; on a triangle uv
    uv: vec2f,
    color: vec4f,
    cell, half_size, border, shadow, shape, shadow_at   // flat: what `dress` needs
}
```

- **`dress(f, fill)`** puts round corners, border and shadow of the box around the effect's own fill, and gives back the fill alone on a triangle, so one effect works on both. `plain(f)` is the built-in look, `texel(f)` and `texel_1(uv)` read the textures as sRGB, and `paint(color, alpha)` multiplies.
- **The numbers come from the command:** `params`, `time` and `reduced_motion` of each `UiCmd`. The renderer has no clock and no settings of its own; `packages/ui` passes on what the player set ([ADR 0014](0014-game-options.md)).
- **Loading** is `platform.Render.add_ui_fx`, `reload_ui_fx` and `release_ui_fx`. `add` and `reload` make the pipelines for `Alpha` on quads at once, so that code the driver refuses is refused there and the old effect stays. Those for triangles, other blends and masks are made when first drawn, and all go with the effect. `Stats.loaded_ui_fx` counts them.
- **Cooking:** a `.saus.wgsl` in `assets/` that includes `ui_fx` is checked against that part (`shader.interface`), and including two of `surface`, `text_fx` and `ui_fx` is refused (`shader.two_kinds`). It is still an asset of the kind `Surface`, as text effects are, so it is read by name and is not in a scope.
- **Hot reload:** `sausage dev` puts a saved effect under the id that the game has. For a file that is not there the game gets the missing surface, which a box cannot show; the renderer draws the same stripes with `ui_missing.frag` instead.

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
  - On a probe (`ui_tests.blood`): order and joining, clips, blends, masks to depth 8 and the ninth, every kind of broken command, an effect's life with nothing left on the GPU, and `@budget(max_heap_allocs: 0)`.
  - On real pixels, on the screen and in a target (`examples/render_proof/src/ui_gpu_tests.blood`): quad, triangles, glyph, additive effect and quad in order; clip; every blend; nested slanted masks and turned boxes with a border and a shadow, each pixel compared with the geometry; seams; effects with their numbers, clock and textures. `blood run examples/render_proof` leaves `/tmp/sausage_ui_proof.png` to look at.
  - `ui_fx` in the cooker (`shader.interface`, `shader.two_kinds`), and a saved effect that changes under its id (`packages/runner`).

## Limits

- **No arbitrary vector SVG runtime parser in `packages/ui`.** Complex vector illustrations are cooked into icon/texture atlases ([ADR 0044](0044-icon-sheets-turntables-and-baked-portraits.md)); `ui.Canvas` targets procedural and dynamic 2D geometry (polygons, polylines, arcs, charts, strokes, wipes).
- **No GPU blur/backdrop-filter pass in v1.** Frosted glass / multi-pass Kawase blur behind UI panels is deferred until a game needs it (`ui_fx` can sample an already-captured `TextureId` from `Render.render_to` when needed).
- **Stencil mask nesting capped at depth 8.** Deeper nesting gives `ui_draw.mask_depth` and leaves out the excess mask cleanly.
- **The edge of a mask is hard.** 2D is drawn with one sample per pixel, and a stencil is yes or no, so a slanted mask shows steps. Draw a border over its edge where that matters.
- **Canvas triangles have no smooth edge of their own.** `ui.Canvas` adds a fringe that fades out.
- **A broken value costs the whole command,** and with it all quads or glyphs that `packages/ui` put into it.
