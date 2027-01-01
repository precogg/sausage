# ADR 0063: Western European Letters, Variable Fonts, Tabular Figures, GPOS Kerning, and Outlines as Data

- **Date:** 2026-12-24
- **Status:** Accepted
- **Refines:** [ADR 0015](0015-rich-text-prompts-and-i18n.md), [ADR 0037](0037-typography-precision-font-cooking-and-studio-harness.md), [ADR 0038](0038-procedural-geometry-and-parametric-layout.md)
- **Amended by:** [ADR 0116](0116-ui-primitives-controls-and-headless-probes.md) (exposes `FontMetrics.tabular_glyph` so `packages/ui` shares `packages/text`'s tabular digit tables)

## Context
A game wrote "68°" and "RB · SALEM HEX", and had to add `·`, `°`, `×` and the accented letters with `extra_chars` to each font. It had cut a static file from a variable font for each weight it wanted, and its clock had digits padded to the widest, though the font had tabular figures. Letters painted on fields or standing in a scene came from a script of the game's own, which read the outlines and the GPOS kerning that the engine did not, into a JSON file in git.

## Decision: `charset = "latin"` is what Western Europe writes with
`latin`, the default, is now the printable characters of Windows-1252: ASCII, the letters and signs of Latin-1 (`é ß ñ Å · ° × ½ « »` and the like), and `€ Œ œ Š š Ž ž Ÿ ƒ „ ‚ ‹ › † ‡ • ‰ ™`, with the dashes, quotes and ellipsis it had. That is 218 characters, where it had 102. `ascii` stays for an atlas half as large.

What it costs, at the default `msdf`:

| Font, px to an em | Before | Now |
| --- | --- | --- |
| Open Sans SemiBold, 40 | 512 × 224, PNG 97 kB | 512 × 484, PNG 214 kB |
| Open Sans SemiBold, 64 | 512 × 428, PNG 142 kB | 1024 × 504, PNG 320 kB |
| Rubik (variable), 40 | 512 × 236, PNG 94 kB | 512 × 476, PNG 183 kB |
| Bungee, 64 | 1024 × 272, PNG 114 kB | 1024 × 600, PNG 229 kB |

So about twice the pixels and twice the bytes: 1 MB of RGBA on the GPU at 40 px, 2 MB at 64 px, and about twice the glyphs to draw when cooking. Kerning pairs grow faster, as they go with the square of the characters: Rubik has 1 946 among the old set and 7 054 among the new one, about 50 bytes of JSON each.

## Decision: variable fonts and tabular figures
```toml
font = "Rubik-Variable.ttf"
weight = 650             # or "semibold"; names as in CSS, 100 to 900
axes = { wdth = 90 }     # any other axis, by its tag
```
- `cook.Font.set_axes([AxisValue])` sets the font as an instance: user values are normalized by `fvar`, bent by `avar`, and rounded to 2.14 as fonts compare them. Outlines take the deltas of `gvar`, shared and private point numbers, intermediate regions, and the points a variation leaves out worked out from their neighbours. Glyphs made of parts move their parts. Widths come from `HVAR` with or without its map, or else from the points of `gvar` that stand for them. `Font.axes()` lists the axes.
- An axis the font has not (`font.no_axis`, with the nearest tag), a value beyond one (`font.axis_range`, with the range) and a weight for a static font (`font.not_variable`) are refused. A static font whose `OS/2` weight is the one asked for is taken as it is.
- The glyphs that the font's own `tnum` (GSUB single substitutions, also through extension lookups) puts for characters of the atlas go into `Face.tabular`, digits and the other signs it has, such as Rubik's parentheses. `LayoutOptions.tabular_digits` shows them, and pads every digit to the widest digit shown, tabular or not, so a font that has tabular forms of some digits only still gives digits all as wide. Two characters of which one is shown by its tabular glyph take no kerning: the pairs of the font are those of the proportional glyphs (Rubik kerns `9,` by −70, its `nine.tf` and comma by nothing), and the cooked face keeps no pairs of tabular glyphs. HarfBuzz kerns the glyphs shown instead; for Rubik the two agree, as its tabular glyphs have no pairs.
- Text layout refuses a face whose characters are not Unicode scalar values (above U+10FFFF, or surrogates), and keeps the tabular glyphs apart from the others.

## Decision: kerning from GPOS
`Font.kerning(glyphs)` reads pair adjustments of format 1 (glyph by glyph) and 2 (by classes), also through extension lookups. In one lookup the first subtable that has a pair decides it; lookups add up. It asks only about the glyphs of the atlas, so classes of thousands of glyphs cost nothing.

Which features count is decided as HarfBuzz decides it for Latin text without a language: the script `latn`, else `DFLT`, else `dflt`, and of it the default language system, with its required feature. GPOS and GSUB both. The features of single languages do not count: FreeSans kerns `L·` by −105 for Catalan only, and other text does not get it. A font without such a script has no GPOS kerning, and without a GPOS `kern` feature there the old `kern` table counts, as in shapers. Lookup flags are honoured as far as pairs and single substitutions go: with `GDEF`, a lookup that passes over bases, ligatures, marks, marks of another attachment class, or marks outside its mark filtering set does not kern a pair with such a glyph nor substitute it. Kerning across a passed-over mark is not kept, as a face has pairs of characters that stand side by side.

## Decision: a hostile font gives a diagnostic
- Every read goes through the bytes of its own table, and below that of its own glyph, glyph variation data or tuple: `Font.table_bytes` gives a slice, and an offset past it is `font.bad_file`. So a GPOS that says it is 10 bytes long has a header and nothing more, and a gvar tuple that says it is 1 byte long cannot take its deltas from the next one. Character maps are bounded by their own length, the old `kern` table by its table, since its subtable length overflows past 10 920 pairs.
- Packed runs of points, deltas or flags longer than what is left of their list, point numbers beyond the glyph, a class matrix that is not all there, and `hmtx` shorter than its count are refused.
- Features that share lookups are read once: a language system's feature indices, the feature tables and the lookups each go through a set while they are walked, so 1 000 records with one list of 1 000 lookups are 2 000 reads, not a million.
- One count of work per font, against `FONT_WORK` (40 million steps), covers scripts, features, lookups, subtables, pair records, cells of class matrices, variation tuples and their deltas, and the regions of `HVAR`. Passing it is `font.too_complex`, with how to subset the font. It counts for the whole life of a `cook.Font`, so a cook of one font cannot take longer than that, however its tables point at each other. The largest seen is Inter at 500 with every `latin` character: about 140 000, so the limit is some 280 times that; class kerning goes with the square of the characters asked for, so an atlas of up to about 3 000 characters of a font like Inter fits. The count is a `std.cell.Cell`, so a `Font` is not cloned any more; read it again instead.

## Decision: outlines as data
`outlines = true` puts `text.GlyphOutline` for each character into the cooked file: `ch`, `advance`, and contours of `OutlinePoint { x, y, on }`, in ems with y up, each beginning on the line, with the quadratic control points of TrueType between the points on it. The ink is on the left: outsides turn counter-clockwise, holes clockwise. `FontFile.outline(ch)` finds one, and `GlyphOutline.rings(size, tolerance)` cuts the curves into corners at most `tolerance` ems off.

`geo.triangulate_rings`, `MeshBuilder.fill_rings` and `MeshBuilder.extrude_rings` take such rings. What they go around is filled by the nonzero rule of TrueType, so a ring inside another that turns the other way is a hole, and overlapping loops and loops that cross themselves, as variable fonts have, are filled as the font means them. A ring that turns the other way by itself is filled as a shape of its own, as TrueType fills it.

- Edges are cut where they cross, and where a corner of one lies on another, so that no two cross between corners. A bow tie such as (0,0) (4,2) (0,2) (2,0) fills its 10/3, and one of two equal halves, whose signed area is 0, is no mistake.
- The shape is cut into bands between the heights of all corners and crossings. In each band the edges are walked left to right, counting how often the rings go around; each piece where that is not 0 is filled, and pieces that touch along a whole edge are one. The faces are the filled pieces, zipped by the shorter way across, so a thin band has no slivers. The walls are the boundary of the filled region and nothing else: the two sides of each filled piece, and the parts of each height that are filled on one side only. Faces and walls share every corner, so a letter of overlapping loops stands closed, with no wall inside it.
- What float rounding puts a hair apart is one: heights, and the corners at each height, within a millionth of the largest of the shape's size, its distance from 0 and the height of the walls. A ring thinner than that is `geo.too_thin`, and so is a triangle a mesh would leave out as having no area. Edges that meet a hair from where they were cut may still cross in a band by as much; the ends of its pieces are then kept in order, each a corner of its row. So a rectangle of 1 by 0.000005 is kept, one of 1 by 0.00000005 is refused, and nothing vanishes without a word.

A game that wrote its letters with a script of its own now writes a `.font.toml` with `chars`, `outlines = true` and perhaps `weight`, reads it with `text.read_font`, and gets advances, outlines and kerning from one file that `sausage cook` keeps up to date.

## Decision: the cooked file
The file stays `SAT1`. `tabular` is a field of the face, and `outlines` one beside the icons that is only written when there are some. Both are empty when missing, so files cooked before read as before, and readers from before skip the new fields. A game that asks an older file for an outline gets none from `outline(ch)`. `COOK_VERSION` went up, so every font is cooked again. `sausage cook` tells for each font its characters, atlas size, tabular figures, kerning pairs, outlines and axes (`cook.FontView`, in `--json` too).

## Checks
- `cook`: fonts built by the tests, with `fvar`, `avar`, `gvar` (shared and private points, inferred points, parts), `HVAR`, GPOS (formats 1 and 2, an extension, two lookups, the first subtable deciding) and GSUB (`tnum` of both formats, an extension), with script lists. Every byte of such a font set to 0, 1, 127, 128 and 255, and the file cut by up to 400 bytes, gives an answer or a diagnostic with a fix. A Catalan language system, Cyrillic before `DFLT`, `latn` before `DFLT`, a required feature, a lookup that passes over marks with and without `GDEF`. GPOS declared 10 and 60 bytes long, a gvar tuple declared 1 byte where it has 11, a run of 9 deltas where 8 are left, an old `kern` table cut in its pairs. 2 000 lookups of one 200-glyph class subtable (`font.too_complex`), and 2 000 features sharing 20 000 lookup indices (read once). `.font.toml` with weights by number and name, axes, outlines, and their mistakes, among them `"-700"`.
- By hand, against fontTools 4.61 with the same choice of script, language system and lookup flags: Rubik (variable, at 350, 400 and 700), Inter (variable, at 500 with `opsz` 20), Ubuntu Sans Mono (variable, 300), Open Sans, Barlow Condensed, Graduate, Bungee, and FreeSans (412.2, which kerns Latin nowhere, and 412.4, whose Latin kerning is 6 933 pairs without the Catalan `L·`). Over all 218 characters of `latin` and their tabular glyphs: outlines within 0.013 units, widths within 0.014 units, the same GPOS kerning pairs (Rubik 7 054, Inter 5 556, Bungee 2 743, Barlow 2 147, Graduate 273) and the same `tnum` substitutions. Rubik 700 laid out as `9,876.50 1:09 (9,9) 7.1% 19.-4`, proportional and tabular, puts every pen within 0.03 units of fontTools. Every character of `latin` of Rubik at 300 and 900, Inter at 900, Barlow Condensed Black Italic, FreeSans and Ubuntu Sans Mono at 700 extrudes to a closed solid with nothing left out.
- `text`: tabular glyphs in a layout, all digits as wide and no kerning of proportional glyphs on tabular ones, a face with a character beyond Unicode refused, rings within their tolerance, outlines through a cooked file and back. `geo`: holes, two holes level with a corner, overlapping outsides, rings that cross themselves, both bow ties, a lone ring that turns the other way, overlapping squares and a letter of overlapping loops as closed solids, 90 random sets of rings that cross themselves and each other (on a grid, far from 0, and very small) against an area worked out apart and as closed solids, a thin rectangle kept and a thinner one refused, and refusals.

## Limits
- `MVAR` is not read: a variable font keeps the cap height, x-height and line measures of its default.
- GPOS values that vary with the axes (device tables) are not read; kerning is that of the default.
- Only `kern`, and `tnum` among GSUB features; nothing else is shaped. `FeatureVariations` are not read.
- `avar` version 2 is read as version 1.
- Variable fonts often keep loops that overlap. In the atlas they can have the dents where loops cross that ADR 0015 tells of; outlines and `extrude_rings` fill them as the font means them.
- Kerning across a mark that a lookup passes over, contextual and chained kerning, and every GPOS lookup type but pair adjustment are not read.
- Fonts with PostScript outlines (`CFF`, `CFF2`) are still refused with how to convert them.
