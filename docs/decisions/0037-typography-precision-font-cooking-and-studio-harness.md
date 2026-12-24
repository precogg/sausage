# ADR 0037: Exact Type, Fonts as Text Files, and a Readable Dev Overlay

- **Date:** 2026-12-23
- **Status:** Accepted
- **Refines:** [ADR 0013](0013-pictures-of-play.md), [ADR 0015](0015-rich-text-prompts-and-i18n.md), [ADR 0017](0017-asset-files.md), [ADR 0020](0020-live-timeline-and-rolling-dvr.md), [ADR 0030](0030-dev-perf-hud-and-flight-recorder.md)
- **Moved out:** icon sheets, the turntable and baked portraits are in [ADR 0044](0044-icon-sheets-turntables-and-baked-portraits.md)

## Context
Headings sat off center, since fonts differ in the room above their capitals. Clocks jittered, since digits differ in width. A font in `assets/` was no asset: somebody had to run `sausage font`. And the panels of `sausage dev` were in the pixel letters of `ui`, at twice their size on most windows, and lay under the game's own text, as a frame draws all glyphs after all quads.

## Decision: measures and fit in `text`
- `Face.cap_height` and `x_height` come from the font's `OS/2` table, or are measured on `H` and `x`. `max_digit_advance` is that of the widest digit, and 0 where it is unknown.
- `LayoutOptions.valign` is `Top`, `Baseline`, `BoxCenter` or `CapCenter`, within `box_height`. `CapCenter` puts the capitals in the middle.
- `tabular_digits` gives each digit the room of the widest. `fit_width` makes the text smaller until it fits, and never smaller than `min_fit_size`.

## Decision: `.font.toml`
```toml
font = "display.ttf"      # beside this file
kind = "msdf"             # or sdf
px_per_em = 48
charset = "latin"         # or ascii; or chars = "0123456789:"
extra_chars = "★●"
```
It is cooked to one file: `SAT1`, the length of the measures and the measures as JSON, the length of the picture and the PNG. `text.read_font(platform.Assets.read("display.font.toml"))` gives both. The `.ttf` counts as one of its sources, so an edit of either cooks it again and runs `on_reload`. A font that is missing has a box for each character.

## Decision: panels over the game
`render.add_overlay` takes quads and glyphs for the next frame, and draws them after all of the game. Each call is one layer, so the glyphs of a panel lie on its own quads and under those of the next panel. Before this, no order of calls could put a panel over the game's text.

## Decision: a monospaced font for tools
- `ui.Mono` writes UTF-8 in cells of whole pixels, so each letter falls on the pixels in the same way. It refuses a font whose letters differ in width. A `View` whose context has one measures and draws with it, so what can be clicked is where it is seen. Without it, everything is as before, and games see no change.
- The font is OpenMono SemiCondensed Medium, under the SIL Open Font License, whose text is beside it. `tools/make_dev_font.ts` makes `packages/runner/font/overlay.font` (110 kB) from a pinned commit, which it checks by its hash. It has ASCII, and arrows, lines, blocks and a few signs.
- Panels write at 8 px a cell, which is about 14 px to an em, or at 7 px when `compact`, both times the display's scale. A button in F9, `sausage dev --text normal|compact|PIXELS`, and this in `sausage.toml` set it:
```toml
[dev.panels]
text = "compact"
```
- Values are bright, and their names dim. Numbers end at the same column.
- **It never ships.** The font is a file of `packages/runner`, which `sausage build` refuses in a ship target. The runner reads it at its start. When it is missing, the runner warns and goes on in pixel letters.

## Decision: contact sheets with words
`observe.compose_sheet(pen, tiles)` puts pictures in rows, each under its `label` and `subtitle`, and says in `Sheet.tiles` where each one is, for a JSON file beside it. `observe.Pen` writes on a `Canvas` without a GPU, by the same rule as the glyph shader, or in pixel letters. The filmstrips of `sausage ask` and `sausage loop wait` are such sheets, so a label covers nothing of the game now.

## Consequences
- `observe` needs `ui` and `text`. Neither needs it, and both are in Ring 1.
- A `.font.toml` replaces `sausage font` for most games. The command stays for those who want the PNG.

## Checks
- `text`: the four alignments, equal widths of `1:11` and `8:88`, fitting, and a font file that is cut short. `cook`: measures with and without `OS/2`, and cooking again after an edit of the `.ttf`.
- `render_proof`: a layer covers the game's text, and the next frame has none. `ui`: cells, UTF-8, and no allocation while drawing.
- `observe`: words stay over their own picture. `runner`: all panels at both sizes, on a GPU; set `SAUSAGE_PANELS=DIR` to get the pictures.

## Limits
- `ui.Mono` does no shaping and no ligatures. A character that the font lacks is a `?`.
- `Canvas.draw_glyphs` draws no outlines and turns nothing.
- `sausage look` shows the game without the panels, as before.
