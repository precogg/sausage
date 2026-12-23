# ADR 0044: Icon Sheets, Turntables and Baked Portraits

- **Date:** 2026-12-23
- **Status:** Accepted
- **Split from:** [ADR 0037](0037-typography-precision-font-cooking-and-studio-harness.md), whose other parts are built

## Context
Three gaps are left of what ADR 0037 first proposed. They do not depend on each other, and each can be accepted alone.

1. `cook.make_atlas` takes an icon as one filled SVG path. Badges of several colors need a tool from outside.
2. Nothing makes a picture of a mesh from all sides with one call.
3. A screen with dozens of characters cannot keep a render target for each.

## Proposal: `.icons.toml`
```toml
mode = "color_png"          # or msdf_svg
px_size = 64
[icons]
star   = { svg = "svg/star.svg", advance = 1.1 }
shield = { png = "png/shield.png", advance = 1.15 }
```
- It is cooked to the `SAT1` file of ADR 0037, and its sources are followed in the same way.
- `msdf_svg` merges the paths of an icon to one shape, for icons that the game colors.
- `color_png` packs PNGs, and SVGs drawn by a rasteriser in Blood: paths, rectangles, circles, polygons, groups, transforms, flat fills and strokes. Anything else gives `atlas.unsupported_svg_feature`, with the advice to export a PNG.

## Proposal: `observe.Turntable`
`turntable_cameras(spec)` gives six named cameras (front, right, back, left, top, three quarters) that fit a `core.Aabb`. The caller renders each with `platform.Render.render_to` and gives the pictures to `observe.compose_sheet`.

## Proposal: `platform.Render.bake_target`
`bake_target(target, mipmaps) -> TextureId` copies the color of a render target into an ordinary texture, on the GPU. The caller can release the target at once. It works without a window too, and in an `assets.AssetScope`.

## Checks to pass
- Icons: cached when nothing changed, cooked again after an edit of a source, and a diagnostic for each fault in the file.
- Cameras: thin, tall and cubic boxes fit their pictures.
- Baking: after the target is released, `Stats.loaded_targets` is 0 and the texture looks the same.
