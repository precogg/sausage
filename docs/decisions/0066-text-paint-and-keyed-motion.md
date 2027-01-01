# ADR 0066: Text With an Outline, a Shadow and a Shader From Its Style, and Things That Go to Their New Place by Themselves

- **Date:** 2026-12-24
- **Status:** Accepted
- **Refines:** [ADR 0036](0036-ui-stage-transforms-canvas-and-fx.md), [ADR 0059](0059-shared-focus-dialogs-and-headless-navigation.md)
- **Builds on:** [ADR 0015](0015-rich-text-prompts-and-i18n.md), [ADR 0018](0018-unified-time-timelines-and-feel.md), [ADR 0037](0037-typography-precision-font-cooking-and-studio-harness.md)
- **Amended by:** [ADR 0101](0101-hot-state-save-and-load.md) (the engine's types save with `core.HotState` and no longer derive `bind.Pack`), [ADR 0116](0116-ui-primitives-controls-and-headless-probes.md) (adds width-constrained plain labels via `View.label` and `Style.tabular_digits`/`Style.scaled`)

## Context
The first full game wanted two things of `packages/ui` that it built itself.

- **Lettering.** Its labels are stickers: an outline around the letters and a hard shadow of both, or a chrome or chalk shader. A `ui.Style` gave text a color and a font and nothing more, so the game laid each label out with `text.Kit` and drew it with `v.rich`, setting the shader of every span by hand. Buttons and the other controls could not have it at all. Everything needed was there already: the built-in text shader has an outline, a glow and a shadow in `p0..p3`, `GlyphQuad` has an outline color, and `text.Effects` knows text shaders by name. Only the style did not lead to them.
- **Things that move to their place.** Its hands of cards deal: a new card comes from where its player stands, a card whose player gets ready drops into the fan, turning and shrinking, and the card of a player who left falls behind the shelf. The game kept a pose for each card in its state and moved it a sixtieth of the way each tick, so the cards moved differently at other frame rates, jumped in a replay, and a leaving card could still be pressed.

## Decision

### 1. `TextPaint` in the style
`ui.Style.text_paint: ui.TextPaint { outline, outline_px, glow_px, shadow, shadow_offset, fx, params }`, with `TextPaint.outlined(color, px)`, `.with_shadow(color, x, y)`, `.with_glow(px)`, `TextPaint.shader(fx, params)` and `.with_shader(...)`, and `Style.with_text_paint`. The default is plain text, as before.

It is drawn where every one-line label is drawn, in `emit_label`: `text`, `button`, the labels of steppers, sliders, toggles and tabs, and text boxes. There is no second path for text.

- **In a font or a `Mono`** it is the glyph shader's. The outline color goes to `GlyphQuad.out_*`; without `fx`, `p0` is the outline's width and `p1` its glow (the built-in look of `text_fx.part.saus.wgsl`); with `fx`, that shader gets `params` as `p0..p3`, and the outline color too. The shadow is a second set of glyphs under the first, moved by `shadow_offset`, in the shadow color, with an outline of the same width in that color when there is an outline: a hard shadow of both, as a sticker has. It is drawn without the shader, because a shader such as chrome would paint the shadow as well. The built-in shader's own shadow (`p2`) is not used: it falls only to the lower right and only in the outline's color.
- **In the built-in letters**, which are squares, the outline is each square grown by `outline_px` (one pixel of the letters when 0) under the letters, and the shadow is that again, moved. They have no glow and no shader.
- Sizes are in the units of the text, so they grow, turn and slant with it in a stage or a transform (`glyph_through` already scales `p0..p2`).
- A size that is no number, or below 0, counts as 0 and is told (`ui.bad_text_paint`); a shader on the built-in letters is left out and told (`ui.text_fx_needs_font`), both when `text` or `button` is declared.
- A label in a clip is left out only when its box, grown by how far its outline, glow and shadow reach, is outside the clip.
- `TextPaint` takes the place of the effects that a game put on `text.Kit` layouts for one line of lettering. ~~Fitting text into a width, wrapping, alignment within a rect,~~ (plain-text fitting, wrapping, and line alignment are provided by `View.label` / `fit_text` since [ADR 0116](0116-ui-primitives-controls-and-headless-probes.md);) markup and the typewriter still go through `text.Kit` and `v.rich`, whose spans set their own shader.

### 2. In a theme
`ui.FontToken` has the same parts, by the same names as in TOML (dual parity): `outline`, `outline_px`, `glow_px`, `shadow`, `shadow_x`, `shadow_y`, `shader` and `params` (up to four numbers). In a `.theme.toml`:

```toml
[fonts]
title = { font = "display", size = 64, outline = "#000", outline_px = 3, shadow_offset = [0, 4], shader = "chrome", params = [0.35] }
```

`shadow_offset = [x, y]` is shorthand for both. An outline or a shadow with a size and no color takes the theme's `outline` or `shadow` color. `to_toml` writes only what is not the default, and reads back the same. `ThemeTokens.text_paint(role, fonts)` gives the paint, and `text`, `button` and `controls` use it.

A theme names a shader; the view needs its id. `ui.Fonts` now also knows text shaders by name: `fonts.add_shader(name, id)`, or `fonts.add_shaders(effects)` for all of a `text.Effects`, under the names its markup uses. `ThemeTokens.problems(fonts)` tells a shader it does not know (`theme.unknown_shader`, with the nearest name), and until it is known that role's text is drawn without it. `check` refuses colors out of range, sizes below 0 and more than four numbers.

### 3. `motions` and `glide`
```blood
v.motions("hand", ui.Box { w: .Fill, h: .Fill }, mut s.hand, now) { mut v =>
    for c in cards {
        v.pane(c.key, c.rect, .None) { mut v =>
            v.glide("card", FILL, ui.Glide { motion: theme.motion.normal, enter_at: .Some(spot), exit: ui.Shift { y: 400.0f32 } }) { mut v => card(mut v, c) }
        }
    }
}
```

A **group** (`View.motions`) lies like an overlay, filling what it is in unless its box says otherwise. A **glide** in it, at any depth, lies like an overlay too, and is known by its id. Each frame, after layout, a glide's place is measured in the group's units from the group's corner, through any stage or transform between them: its middle, its size, and its turn. When that differs from where its item was going, its item goes from where it shows now to the new place, in `glide.motion` (a `MotionToken`: a `time.SimTime` duration and a `time.Ease`). The rest of the frame sees the glide's space moved there: everything in it is drawn where it shows.

- **The caller's time.** `now` is the game's `time.SimTime`. An item holds its `from`, `to`, `start`, `duration` and `ease`, and where it shows is a function of `now` only (`MotionItem.at`). Frames that are skipped, held, or drawn twice at one `now` look the same, a replay looks the same, and the speed does not depend on the frame rate. An item keeps its segment until its target changes, also after it arrived, so going back in time within a segment gives the same place again. Going back past a change of target, or past the moment something began to leave, needs the `Motions` of that moment: a game that scrubs keeps it with the rest of its state and restores it.
- **Coming in.** A glide that has no item comes from `enter_at` (a rect in the group's units) or else from its own place, with the `enter` shift on it (`Shift { x, y, turn, scale, alpha }`). With neither it is there at once.
- **Leaving.** An item whose glide is not declared in a frame its group is declared leaves: from where it shows, and as opaque as it shows, to its place with `exit` on it, and is then gone. The exit's `alpha` is a share of the opacity it had, so one that leaves while it fades in fades out from there. Its body is not called any more, so the view keeps a copy of what the glide drew in the frame before (the commands it drew, which begin and end with it, and the triangles of its canvases wherever they lie), and draws that copy moved and faded, under what is in the group. Nobody can press, hover or focus the copy: it has no node. It is drawn under the rest so that nothing that can be pressed lies under something that cannot. With no `exit` it is gone at once. Clips inside the copy are left out, and it is cut by the group's clip. The copy refers to the textures, fonts and shaders that it was drawn with: keep them loaded until what uses them has left.
- **Moving while moving** goes on from where it shows. **Coming back while leaving** goes from where the copy shows, and the copy is let go. **Re-keyed** is another thing: the old key leaves, the new one comes in. Turns go the shorter way round. Alpha fades everything the glide drew, canvases too.
- **Reduced motion.** With `ctx.reduced_motion` nothing moves, turns or grows: a glide is where it belongs at once, and only what fades fades, in place. What leaves starts where it was shown, its place, and only fades there; a leaving copy that would only move is gone at once. A copy already on its way out when the wish comes stays where it began to leave, and fades or goes.
- **State.** `ui.Motions { items, cap }` is the game's, as a `ScrollState` and a `DialogState` are, and derives `std.Json`~~, `bind.Pack`~~ and `core.HotState` (without `bind.Pack` since [ADR 0101](0101-hot-state-save-and-load.md)), so it outlives a reload of the code: a new view believes it. The view writes what it computed after a frame into it when the group is declared next, so it is a frame behind what shows, as a `ScrollState` is. `cap` (32, at most 1024) bounds it, leaving items too. Room is counted when everything is declared: the items declared again keep theirs, what is not declared again makes room, and of more than `cap` those that left first go first. So in a full group one thing can take the place of another in the same frame. A new glide that still finds no room is where it belongs at once and is told (`ui.motions_full`). The copies of what leaves are the view's and do not outlive a reload: an item that was leaving then goes on unseen until it is done.
- **Mistakes.** A glide outside a group (`ui.glide_alone`), two glides of one id in a group (`ui.same_glide`), two groups of one id (`ui.same_motions`), a cap of 0 or too large (`ui.bad_motions`), and a glide with a negative duration or a shift that is no number (`ui.bad_glide`) are told with their fix; none of them moves.

### 4. Where focus and the pointer look while something moves
Every space now has two maps to the target: `to_target`, where things show, and `rest`, where they would be if nothing glided.

- **The pointer goes by where things show.** A player clicks what they see; a card that is on its way is pressed where it is. What has no area on the screen (less than a pixel), such as a button that grows in from a scale of 0, cannot be pressed, hovered or wheeled.
- **A click that waits** for the keys of its frame (ADR 0067) finds what it hit in the frame of the click, and keeps its id and the place on it as a share of its box. In the next frame it presses that, at that place of it wherever it now is, and only if the mouse may still reach it; otherwise nothing is pressed. So a click is not taken by something else that moved under the pointer meanwhile, and a click into a text box still puts the cursor where it went.
- **Focus goes by where things belong.** `nav_step`'s spots, where a seat's focus is remembered (for a dialog that gives it back, or for the nearest when it is taken), whether something can be focused at all, how far a scroll reaches, and the scrolling of a list to the focus, all use `rest`. A direction then gives the same answer whatever fraction of the way a frame is at, so it does not depend on the frame rate, and a seat goes to where the thing will be: a card that comes in from the far left toward its place on the right is to the right. A glide that starts from nothing (a scale of 0) can be focused from the first frame, and cannot be clicked until it shows.

### 5. Inspection
`dump_tree().motions` lists each glide with its group, id, `goal`, `shown`, `moving` and `crowded`, and each leaving copy. `emit_debug_draws` outlines where each moving glide belongs, in orange. A glide node is `"glide"` and a group `"motions"` in the node list.

## Consequences
- `Space` has `rest` and `rest_flat` beside `to_target`, and a glide space is placed after layout. For spaces without a glide inside them, `rest` is `to_target`, so nothing that does not glide behaves differently.
- `finish_draws` copies the drawings of what began to leave from the list of the frame before, before it clears it; so that list stays whole until the next `finish_draws`, as it did. `finish`, the older plain quads, cannot show copies and counts them as lost.
- A glide's drawing begins and ends commands of its own, which costs a draw call or two per glide, so that its range can be copied.
- Steady frames, those that move and those with copies, allocate nothing once the vectors have their room (`@budget(max_heap_allocs: 0)`).
- Easing is by `time.Ease`; a `time.Curve` holds a `Vec` and would make the state unable to be `Copy` per item, so it is left for later.
- The game replaces `words` in its kit with `v.text(key, what, style.with_text_paint(...))` (or a theme role), and `Board.deal` with a group of glides whose places are the goals it already computes; the per-tick smoothing and the leaving flag go away.
