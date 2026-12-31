# ADR 0036: 2D UI Stage, Affine Transforms, Clipping, Vector Canvas, and `ui_fx` Shaders

- **Date:** 2026-12-23
- **Status:** Accepted
- **Refines:** [ADR 0003](0003-two-tier-gpu-and-renderer.md), [ADR 0007](0007-gpu-and-render-as-built.md), [ADR 0015](0015-rich-text-prompts-and-i18n.md), [ADR 0035](0035-wgsl-shaders.md)
- **Builds on:** [ADR 0014](0014-game-options.md), [ADR 0018](0018-unified-time-timelines-and-feel.md)
- **Amended by:** [ADR 0116](0116-ui-primitives-controls-and-headless-probes.md) (adds plain wrapped labels, `Style.tabular_digits`/`FontToken.tabular_digits`, `View.last_size`, tagged pointer capture/`pointer_only`, `View.focus_enabled`, `View.virtual_list`, `place_popup`/`TooltipHost`, and a read-only query seam)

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

### 2. `packages/ui`: One View, the List or the Older Quads, and Stages

*As built.* A view is declared as before and ended in one of two ways:

- **`v.finish_draws(seats, mut msgs)`** fills `ctx.draws`, a `ui.DrawList`, in the order things were declared. `ctx.draws.submit()` hands it to `platform.Render.set_ui_draws`; `append` puts one view's list on top of another's, since a frame has one list. All of this ADR is for this way.
- **`v.finish(seats, mut msgs, mut quads)`** goes on making `platform.UiQuad`s and `ctx.glyphs` for `render_frame`, and no caller of it had to change. Both ways run the same layout, focus and drawing code; only the last step writes a quad as the older kind. Upright boxes, text, stages and shadows come through. What those quads cannot say (a canvas, a clip, a mask, a turn, a shader, a border that is not inside) is left out and told once a frame as `ui.needs_draw_list` in `ctx.faults`.

`packages/ui` joins neighbours with one look into one command itself, and gives a clip command only where a clip changes. `ctx.faults` has every mistake of a frame as a `core.Diagnostic` with the widget's key in `path`, each once.

```blood
v.stage("menu", ui.StageSpec { design_w: 1920.0, design_h: 1080.0, fit: .Fit, safe: ui.Insets.all(40.0) }) { mut v => ... }
```

- A stage fills the pane it is in, and what sticks out of the pane is cut off. `Fit` shows all of it in the middle; `Cover` fills the pane and loses what is too much. `StageSpec.place(area)` is that map.
- Anchors keep to what shows: with `Cover` to the part that is not cut off. They keep `safe` free, in design units, and the unsafe edges of the output where those reach further in.
- Layout inside is in design units and knows of no other. After layout each stage and each transform is a `Space` with its way to the target and back; the pointer goes back through it, and directions of a gamepad are those on the target.
- A size that is none gives `ui.bad_stage` and 1920 by 1080. In a pane without any room the stage is left out.

### 3. Transforms (`core.Transform2D`)

*As built.* `core.Transform2D` has six floats and `identity`, `translate`, `scale`, `rotate_deg`, `skew_deg`, `around_pivot`, `mul`, `point`, `determinant`, `inverse` and `is_finite`. `v.transform(key, xform, pivot) { ... }` turns, slants or grows what is inside about a share of its box. Layout does not notice.

- **Boxes** carry the matrix in `UiQuad2.xf`, so corners, borders and shadows go with it.
- **Glyphs** need no new field. The glyph shader slants a quad and then turns it, and every map that is not flat can be written so: the turn is where the x axis goes, and a mirrored map has a height below 0. `ui.glyph_through(glyph, t)` does it, and tests compare it with the matrix at the corners, mirrored and doubled ones too. Outline, glow and shadow of the built-in look are in px, so they grow with it.
- **Canvases** are moved corner by corner, when layout knows where they are.
- **Hits** go through the inverse, clips and masks count, and what is declared last is on top.
- A flat transform, such as a scale of 0, shows nothing and nothing in it takes the focus. One with a part that is no number is left out and told (`ui.bad_transform`).

### 4. Canvas and `Style`

*As built.* `v.canvas(key, box) { mut c => ... }` runs at once and writes `UiVert2`s and indices into the frame's own vectors. (0, 0) is the box's top left, in the units of the stage.

- **Filled:** `polygon` (convex or with bays, whichever way round, by ear clipping), `polygon_colors`, `gradient` (a color for each corner of a box), `disc`, `wedge`, `ngon` and `star`. A `Fill` is `Flat` or `Linear` between two points.
- **Strokes:** `polyline`, `polyline_widths`, `curve` (through all points), `bezier`, `arc` and `ring`, with a `Stroke { width, color, join, miter_limit, cap, dash, dash_offset, progress, closed }`. `progress` and dashes go by the length of the line. The pieces lie side by side, so a stroke that lets light through is even at its bends.
- **The soft edge** is a strip that fades from full to nothing, half inside and half outside. It is one pixel of the *screen*: its width comes from the inverse of the stage and transforms around it, for each edge's own direction. A line thinner than a pixel is as faint as it is thin.
- `set_paint` gives the shapes after it a texture, a shader or a blend. They see 0 to 1 across the shape, or along a stroke.
- A canvas with fixed sizes knows them. Any other is drawn before layout, so it has the size of the frame before; the first time it takes the pane's, and is stretched into its place.
- Shapes that cannot be (too few points, a number that is none, an outline that crosses itself) are told as `ui.bad_shape`.
- **`Style`** has `shadow_color`, `shadow_offset`, `shadow_spread`, `border_mode` (`Inside`, `Center`, `Outside`), a `font` of `ctx.fonts` with its `size`, and `paint` for a shader, textures and a blend.

### 5. Scissor Clipping, Scroll Containers, and Stencil Shape Masks

*As built in `packages/ui`:*

- **`v.clip_rect(key, box) { ... }`** and `v.scroll` cut to a rectangle of whole pixels, inside the ones around them. What is wholly outside is not put in the list. A clip is always upright: **in a transform that turns or slants it is the box around the box**, so things stick out at the corners. For the exact shape put it in a `clip_shape`, as the cards of `examples/sandbox_ui_stage` do.
- **`v.clip_shape(key, box, { mut c => ... }) { ... }`** takes its shape from a canvas. It turns with everything else, and cuts the pointer as well as the picture. The ninth in each other is told (`ui.mask_overflow`) and does not cut.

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

An effect has eight numbers and one color of its own. `ui.Color.packed` puts a further color into one of the numbers and `color_of` takes it out again, to 8 bits a channel, which a float holds exactly.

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

### 7. Controls and Themes (`packages/ui`)

*As built.*

- **Controls:** `image(key, box, tex, ImageSpec { uv, tint, fit, tex_w, tex_h, slice_scale, fx })` with `Stretch`, `Fit`, `Cover` and `NineSlice(Insets)`; `stepper(key, label, value_text, on_prev, on_next)`; `slider(key, label, shown, value_01, step, on_change)`; `toggle(key, label, checked, on_toggle)`; `tabs(key, labels, active, on_select)`; `grid(key, cols, box)`; `scroll(key, box, mut state)`; `text_input(key, box, mut buf, opts)`; `pressable(key, box, msg)`, a button made of other widgets; and `rich(key, layout, effects, typed)` for what `text.Kit` laid out, in its place among the rest. All but `tex_w` and `tex_h` can be left out of `ImageSpec`; the fits other than `Stretch` need those two.
- **Each control is one thing to focus.** Left and right change a stepper or a slider and never leave it by accident; the mouse uses its parts. The game keeps the value and gets a message. `ctx.look` is how controls look.
- **A slider needs what it shows in words** (`shown`), which only the game can say, and may be empty. The mouse holds it until it is let go, also beside it. Where the mouse is on it is known after layout, so its message comes with the next frame.
- **Scrolling** is by the wheel (`SeatNav.scroll_x`, `scroll_y`; the innermost list that can still go that way) and by the focus, which is brought into view through every list around it. The game keeps a `ScrollState`, hears of a move a frame later, and may set it.
- **Text:** `ui.TextBuf` is UTF-8 at all times, and its cursor goes over whole characters: an accent with its letter, a joined picture sign as one. Confirm or a click opens the box, `v.keyboard(input, seat)` gives it the keys, and Enter, Escape, the cancel button or a click elsewhere closes it. Meanwhile that seat's moves are not taken for menu moves. `v.editing()` says where to put the system's own input window.
- **Focus:** the nearest that way is measured between boxes on the target, not between their middles: what is straight ahead comes first, and a wide row is ahead of everything above and below it. This holds for every view. `v.focus_override(id, dir, target)` goes before that. When its target is not there, the nearest is taken.
- **Themes:** `ui.ThemeTokens { colors, fonts, radii, outlines, shadows, motion, extra }`, in Blood or as a `.theme.toml`:

```toml
[colors]
accent = "#ffc44d"
[fonts]
title = { font = "display", size = 64 }   # a name of ctx.fonts; `body = 18` is a size alone
[radii]
medium = 12
[shadows]
high = [4, 6]
[motion]
quick = { duration = "9f", ease = "back-out" }
[extra]
moss = "#44aa77"
```

  Every token that is left out has its default. `from_toml(text, path, tick_hz)` and `to_toml()` lose nothing either way. A mistake says where it is and what was meant: `theme.unknown_token`, `bad_value`, `given_twice`, `unknown_font`, `bad_toml`, and `time.*` for durations and eases. `text(role, fonts)`, `panel()`, `button(fonts)` and `controls(fonts)` make styles of it. The file is an asset of the kind `Data` ([ADR 0043](0043-show-and-data-assets.md)): checked when it is saved, and `on_reload` runs again.

### 8. Observability

*As built.* `v.dump_tree()` has for each node its box in the units of its stage and its upright box on the target, `transform`, `clip`, `mask_depth`, `visible`, `fx`, `parent`, and who can focus it, does, hovers over it or writes in it; and the frame's `faults`. `v.emit_debug_draws()` draws outlines on top of `ctx.draws`, turned and slanted as the widgets are, with clips in violet and a badge for each seat; `emit_debug_overlay(mut quads)` is the same for the older quads, where a turned box shows as the box around it. `ctx.draws.view()` has the commands with the clip and the mask depth that hold for each.

## Consequences

- `packages/ui` and `packages/render` support arbitrary stylized 2D design systems (cartoon slanted stickers, hand-drawn vector strokes, metallic shader effects, broadcast wipes, multi-pane HUDs) with zero external UI middleware.
- Interleaved `UiCmd` batching preserves exact painter's order across quads, vector meshes, MSDF text, and custom `ui_fx` passes while keeping draw call counts low via run coalescing.
- `packages/gpu` and `packages/sdl3/csrc/gpu.c` gain minimal 8-bit stencil support for 2D masks (reusable later by 3D rendering effects if needed).

## Checks

- `packages/ui` unit tests:
  - Stages at 16:9, 16:10, 21:9 and in split-screen panes, `Fit` and `Cover`, with the pointer in the middle of a button; safe areas.
  - Turned, slanted, mirrored and flat transforms with hits at the edge of the shape; `glyph_through` against the matrix.
  - The area of polygons with bays, stars, discs, every join and cap, dashes and `progress`; soft edges of one pixel on the screen; no place of a stroke drawn twice; every shape that cannot be.
  - Every widget with a gamepad and the mouse, four seats at once, lists in lists, text with accents and joined signs.
  - The order of the list, clips and masks in each other, `append`, and `@budget(max_heap_allocs: 0)` on a frame of more than 200 nodes with canvases, a mask, a list and all controls.
- `examples/sandbox_ui_stage`: five screens, in one pane and in four, drawn by the renderer and beside it by a small rasteriser on the CPU (`raster.blood`) that knows only what `ui_draw.blood` promises. It leaves both as pictures in `/tmp` and says how much of them differs: 0.3 % of the pixels, two thirds of them in the shader that the CPU does not have, and most others on the hard edges that the renderer gives to upright square boxes.
- `packages/render` & `packages/cook` tests:
  - On a probe (`ui_tests.blood`): order and joining, clips, blends, masks to depth 8 and the ninth, every kind of broken command, an effect's life with nothing left on the GPU, and `@budget(max_heap_allocs: 0)`.
  - On real pixels, on the screen and in a target (`examples/render_proof/src/ui_gpu_tests.blood`): quad, triangles, glyph, additive effect and quad in order; clip; every blend; nested slanted masks and turned boxes with a border and a shadow, each pixel compared with the geometry; seams; effects with their numbers, clock and textures. `blood run examples/render_proof` leaves `/tmp/sausage_ui_proof.png` to look at.
  - `ui_fx` in the cooker (`shader.interface`, `shader.two_kinds`), and a saved effect that changes under its id (`packages/runner`).

## Limits

- **No arbitrary vector SVG runtime parser in `packages/ui`.** Complex vector illustrations are cooked into icon/texture atlases ([ADR 0044](0044-icon-sheets-turntables-and-baked-portraits.md)); `ui.Canvas` targets procedural and dynamic 2D geometry (polygons, polylines, arcs, charts, strokes, wipes).
- **No GPU blur/backdrop-filter pass in v1.** Frosted glass / multi-pass Kawase blur behind UI panels is deferred until a game needs it (`ui_fx` can sample an already-captured `TextureId` from `Render.render_to` when needed). An effect as large as a pane is a layer over its finished picture, and `box_px` gives its size ([ADR 0061](0061-pane-layers-and-lamp-falloff.md)).
- **Stencil mask nesting capped at depth 8.** `packages/ui` tells the ninth as `ui.mask_overflow` and never sends it; in a list from elsewhere it gives `ui_draw.mask_depth` and is left out cleanly.
- **The edge of a mask is hard.** 2D is drawn with one sample per pixel, and a stencil is yes or no, so a slanted mask shows steps. Draw a border over its edge where that matters.
- **Canvas triangles have no smooth edge of their own.** `ui.Canvas` adds a fringe that fades out.
- **A broken value costs the whole command,** and with it all quads or glyphs that `packages/ui` put into it.
- **Clips are upright rectangles.** In a turned transform a clip or a list is cut at the box around it; put it in a `clip_shape` for the exact edge.
- **Some things are a frame late:** the size of a canvas that is not fixed, the message of a dragged slider, and the state of a scrolled list.
- **An outline that crosses itself** is told and drawn only in part. A stroke whose bends are nearer to each other than it is wide covers itself there, which shows when it lets light through.
- **Text boxes** have one line, ~~no selection and no clipboard~~ (paste via [ADR 0067](0067-text-entry-in-the-state-and-controls-the-game-draws.md); single-line selection and ordered clipboard drain via [ADR 0116](0116-ui-primitives-controls-and-headless-probes.md)), and hear one seat at a time.
