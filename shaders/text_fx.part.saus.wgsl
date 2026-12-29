// Include this in a text effect, a fragment shader for glyphs, and write
//
//     @fragment fn main(g: TextGlyph) -> @location(0) vec4f
//
// The result is what the display shows (sRGB, not linear light) with the color already multiplied by its alpha: `paint`
// makes it from a color and a coverage. Return `plain(g)` for the built-in look. A file x.saus.wgsl in a game's assets/ is
// cooked by itself, and including this part is what makes it a text effect. Hand what platform.Assets.read gives to
// platform.Render.add_text_fx. The declarations below are the whole interface: add no resources of your own. Where a glyph
// is and how it turns is up to the game's code.
//
// An atlas of distances is loaded with srgb off. A texture loaded with srgb on is a picture, such as an icon, and covers its
// whole quad.
#include "common"
#include "text_io"

struct TextBatch {
    atlas_px: vec2f, // size of the atlas
    range_px: f32,   // atlas pixels over which distances go from outside to inside
    is_picture: u32,
}

@slot(0) var<uniform> batch: TextBatch;
@slot(0) var atlas: texture_2d<f32>;
@slot(0) var atlas_smp: sampler;

fn paint(color: vec3f, alpha: f32) -> vec4f {
    return vec4f(color * alpha, alpha);
}

fn over(top: vec4f, below: vec4f) -> vec4f {
    return top + below * (1.0 - top.a);
}

// Screen pixels to an atlas pixel here, which follows from how the glyph is scaled and turned.
fn screen_scale(g: TextGlyph) -> f32 {
    let step_x = dpdx(g.atlas_uv) * batch.atlas_px;
    let step_y = dpdy(g.atlas_uv) * batch.atlas_px;
    return 1.0 / max(sqrt(0.5 * (dot(step_x, step_x) + dot(step_y, step_y))), 1e-4);
}

// The glyph's edge, moved by `offset` (in uv): px on the screen, above 0 inside. Never another glyph of the atlas.
fn edge_px_at(g: TextGlyph, offset: vec2f) -> f32 {
    let uv = clamp(g.atlas_uv + offset, min(g.cell.xy, g.cell.zw), max(g.cell.xy, g.cell.zw));
    let d = textureSampleLevel(atlas, atlas_smp, uv, 0.0).rgb;
    let middle = max(min(d.r, d.g), min(max(d.r, d.g), d.b));
    return (middle - 0.5) * batch.range_px * screen_scale(g);
}

fn edge_px(g: TextGlyph) -> f32 {
    return edge_px_at(g, vec2f(0.0));
}

// How much of the pixel is inside the glyph grown by `grow` px.
fn covered(g: TextGlyph, grow: f32) -> f32 {
    if batch.is_picture != 0u {
        return 1.0;
    }
    return saturate(edge_px(g) + grow + 0.5);
}

// A picture's own color, or white.
fn texel(g: TextGlyph) -> vec4f {
    if batch.is_picture == 0u {
        return vec4f(1.0);
    }
    let t = textureSample(atlas, atlas_smp, g.atlas_uv);
    return vec4f(to_srgb(t.rgb), t.a);
}

// The built-in look: the color, inside an outline when that has any alpha. With p left at 0 that is all there is.
//   p.x  width of the outline, px; 0 is about a third of the glyph's reach
//   p.y  how far the outline glows, px
//   p.z  how far a shadow falls to the lower right, px
//   p.w  how much darker the color gets toward the foot of the glyph, 0 to 1
fn plain(g: TextGlyph) -> vec4f {
    let own = g.color * texel(g);
    let fill = own.rgb * (1.0 - saturate(g.p.w) * saturate(g.glyph_uv.y));
    if batch.is_picture != 0u {
        return paint(fill, own.a);
    }
    let d = edge_px(g);
    let reach = batch.range_px * 0.5 * screen_scale(g);
    var result = paint(fill, own.a * saturate(d + 0.5));
    if g.outline.a > 0.0 {
        let width = min(select(max(reach * 0.35, 1.0), g.p.x, g.p.x > 0.0), max(reach - 0.5, 0.0));
        var ring = saturate(d + width + 0.5);
        if g.p.y > 0.0 {
            let glow = saturate(1.0 + (d + width) / max(min(g.p.y, reach - width), 0.5));
            ring = max(ring, glow * glow);
        }
        result = over(result, paint(g.outline.rgb, g.outline.a * ring * g.color.a));
    }
    if g.p.z > 0.0 {
        // One px to the right and down on the screen, in uv. Quads that turn take their shadow along.
        let px = (dpdx(g.atlas_uv) + dpdy(g.atlas_uv)) * min(g.p.z, reach);
        result = over(result, paint(g.outline.rgb, 0.6 * g.color.a * saturate(edge_px_at(g, -px) + 0.5)));
    }
    return result;
}
