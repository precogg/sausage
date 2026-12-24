# ADR 0044: Icon Sheets, Turntables and Baked Portraits

- **Date:** 2026-12-23
- **Status:** Accepted
- **Split from:** [ADR 0037](0037-typography-precision-font-cooking-and-studio-harness.md), whose other parts are built
- **Refines:** [ADR 0015](0015-rich-text-prompts-and-i18n.md), [ADR 0017](0017-asset-files.md), [ADR 0027](0027-scoped-assets-and-transitions.md)

## Context
Three gaps were left of what ADR 0037 first proposed. They do not depend on each other.

1. `cook.make_atlas` takes an icon as one filled SVG path. Badges of several colors needed a tool from outside.
2. Nothing made a picture of a mesh from all sides with one call.
3. A screen with dozens of characters cannot keep a render target for each.

## Decision: `.icons.toml`
```toml
mode = "color_png"          # or msdf_svg
px_size = 64                # the height of each picture in the sheet, 16 to 512
[icons]
star   = "svg/star.svg"     # beside this file
shield = { png = "png/shield.png", advance = 1.15, label = "Shield" }
pad.south = { svg = "svg/south.svg", ascent = 0.9, descent = 0.25 }
```
- It is cooked to the `SAT1` file of ADR 0037. Its JSON has `icons` and `color` beside the fields of the face, so files from before are read as they were. Every picture it names counts as a source.
- In the game: `let f = text.read_font(bytes)?`, `f.load()`, `registry.register_all(f.icons)?`. `load` uploads colors as sRGB with mipmaps, and distances without either. The glyph shader already drew both kinds, so it did not change.
- Without an `advance` an icon is as wide as its picture. A picture is never stretched: it is put in the middle of its room.
- **`color_png`** packs PNGs, and SVGs drawn at four times the size each way and averaged. Pixels that do not show get the color of the nearest that does, and each icon goes on past its edges for an eighth of `px_size` on every side. So neither a filter nor a mipmap down to 8 pixels finds a dark rim or a neighbor.
- **`msdf_svg`** makes one shape of all that an SVG paints, for icons that the game colors. The outlines of all fills and strokes are cut where they meet, and only pieces with paint on one side stay. Distances inside of overlapping shapes would be wrong otherwise.

### Which SVGs
Paths with every command, `rect`, `circle`, `ellipse`, `line`, `polyline`, `polygon`, groups, transforms, both fill rules, flat fills and strokes with all caps and joins but `arcs`, opacity of paints and of groups, `style` attributes, `currentColor`, `viewBox` with `preserveAspectRatio`, namespaces, and entities that stand for text. Anything else that would change the picture gives `atlas.unsupported_svg_feature` with the line, and the advice to export a PNG. A wrong value gives `svg.bad_value`, where a browser would skip it.

Blood's own packages do the groundwork: `xml` splits the file, `svg` parses path data and fills paths by coverage, `image` decodes PNGs. The document reader of `svg` is not used, as it leaves out what it does not know without a word. Nor are its strokes: they have tiny teeth on the inside of a bend, which `msdf_svg` would take for corners.

A file can have 20,000 elements, 64 levels, 512 groups with an opacity and 16 of them in each other. A picture for `msdf_svg` can have 20,000 sides. No number may be above a million.

## Decision: `observe.Turntable`
`observe.turntable_cameras(Turntable { bounds, fov_deg, aspect, margin, even })` gives six named cameras: front, right, back, left, top and three quarters. Figures look along +Z, so `right` stands at -X. All eight corners of the box are in each picture, as near as `margin` lets them. `even` has all six at one distance and with one lens, to compare sizes.

A box that is tiny or huge gets another lens where the renderer, which shows 0.1 to 200 m, would cut it. A box without a size is taken to be 1 cm. One that fits nowhere gives `turntable.bad_spec`. The caller renders each with `platform.Render.render_to` and gives the pictures to `observe.compose_sheet`.

## Decision: `platform.Render.bake_target`
`bake_target(target, mipmaps) -> TextureId` copies the color of a render target into an ordinary texture, bit for bit and on the GPU. The target can be released at once, or draw the next portrait. What is no target gives `render.unknown_target`.

- It stands on a new call of the lower contract, `platform.Gpu.copy_texture(from, mipmaps) -> TextureId`. A pass of a shader would have gone through sRGB and back.
- `AssetStore.own_texture(scope, texture, bytes)` gives a texture to an `AssetScope`, which releases it with the rest and counts its `bytes`. `drop_texture(texture)` does so earlier. They are in the inspection view of the store.
- The runner keeps count of baked textures. After a reload, the bakes of `on_reload` get the ids they had, in their order, so a reload leaves none behind.

## Checks
- **SVG:** the same square in twelve spellings, fill rules, group opacity, caps, joins, `viewBox`, and a fault of each kind with its line. A file cut at each byte, and with each byte replaced by six others, gives a picture or a diagnostic.
- **Shapes:** seven ways to build one square have the same distances, inside and out. For random shapes, no edge is nearer than the distance says.
- **Icons:** cached when nothing changed, cooked again after an edit of an SVG or a PNG, and a diagnostic for each fault in the file. On a GPU, no pixel of an edge is off the mix of icon and ground.
- **Cameras:** thin, tall, flat, cubic, tiny, large and empty boxes, in three aspects, fit their pictures.
- **Baking:** the texture equals the picture of its target on screen, byte for byte, with and without mipmaps, after the target is gone and `Stats.loaded_targets` is 0. Fifty reloads leave the count of textures as it was.
- `blood run examples/render_proof` writes `/tmp/sausage_render_proof_icons.png`, with icons at 256, 64 and 32 pixels, and `/tmp/sausage_render_proof_turntable.png`.

## Limits
- No gradients, patterns, clips, masks, filters, dashes, markers, text, `use` or style sheets in SVGs. A file with `<style>` can be exported again with presentation attributes.
- `msdf_svg` ignores colors and opacity: a white shape on a black one becomes part of it, not a hole. Cut it out in the drawing.
- In an `msdf_svg` shape of very many crossings, thinner than a few thousandths of a pixel, an outline can stay open. Its distances are right then, and its corners round.
- A PNG in `assets/` that a sheet names is also cooked as a texture of its own.
- A texture baked from a target has the target's alpha, which is opaque where the sky was drawn.
