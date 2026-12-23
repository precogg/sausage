// Include this first in a text effect, a fragment shader for glyphs, and write
//
//     float4 main(TextGlyph g) : SV_Target0
//
// The result is what the display shows (sRGB, not linear light) with the color already multiplied by its alpha: `paint`
// makes it from a color and a coverage. Return `plain(g)` for the built-in look. Call the file x.text_fx.hlsl; in a game's
// assets/ it is cooked by itself. Hand what platform.Assets.read gives to platform.Render.add_text_fx. The declarations below
// are the whole interface: add no resources of your own. Where a glyph is and how it turns is up to the game's code.
//
// An atlas of distances is loaded with srgb off. A texture loaded with srgb on is a picture, such as an icon, and covers its
// whole quad.
#include "common.hlsli"
#include "text_io.hlsli"

cbuffer Batch : register(b0, space3) {
    float2 atlas_px;  // size of the atlas
    float range_px;   // atlas pixels over which distances go from outside to inside
    uint is_picture;
};

Texture2D atlas : register(t0, space2);
SamplerState atlas_smp : register(s0, space2);

float4 paint(float3 color, float alpha) {
    return float4(color * alpha, alpha);
}

float4 over(float4 top, float4 below) {
    return top + below * (1.0 - top.a);
}

// Screen pixels to an atlas pixel here, which follows from how the glyph is scaled and turned.
float screen_scale(TextGlyph g) {
    float2 step_x = ddx(g.atlas_uv) * atlas_px;
    float2 step_y = ddy(g.atlas_uv) * atlas_px;
    return 1.0 / max(sqrt(0.5 * (dot(step_x, step_x) + dot(step_y, step_y))), 1e-4);
}

// The glyph's edge, moved by `offset` (in uv): px on the screen, above 0 inside. Never another glyph of the atlas.
float edge_px(TextGlyph g, float2 offset) {
    float2 uv = clamp(g.atlas_uv + offset, min(g.cell.xy, g.cell.zw), max(g.cell.xy, g.cell.zw));
    float3 d = atlas.SampleLevel(atlas_smp, uv, 0).rgb;
    float middle = max(min(d.r, d.g), min(max(d.r, d.g), d.b));
    return (middle - 0.5) * range_px * screen_scale(g);
}

float edge_px(TextGlyph g) {
    return edge_px(g, float2(0, 0));
}

// How much of the pixel is inside the glyph grown by `grow` px.
float covered(TextGlyph g, float grow) {
    return is_picture ? 1.0 : saturate(edge_px(g) + grow + 0.5);
}

// A picture's own color, or white.
float4 texel(TextGlyph g) {
    if (!is_picture) return 1.0;
    float4 t = atlas.Sample(atlas_smp, g.atlas_uv);
    return float4(to_srgb(t.rgb), t.a);
}

// The built-in look: the color, inside an outline when that has any alpha. With p left at 0 that is all there is.
//   p.x  width of the outline, px; 0 is a tenth of the glyph's reach
//   p.y  how far the outline glows, px
//   p.z  how far a shadow falls to the lower right, px
//   p.w  how much darker the color gets toward the foot of the glyph, 0 to 1
float4 plain(TextGlyph g) {
    float4 fill = g.color * texel(g);
    fill.rgb *= 1.0 - saturate(g.p.w) * saturate(g.glyph_uv.y);
    if (is_picture) return paint(fill.rgb, fill.a);
    float d = edge_px(g);
    float reach = range_px * 0.5 * screen_scale(g);
    float4 result = paint(fill.rgb, fill.a * saturate(d + 0.5));
    if (g.outline.a > 0.0) {
        float width = min(g.p.x > 0.0 ? g.p.x : max(reach * 0.35, 1.0), max(reach - 0.5, 0.0));
        float ring = saturate(d + width + 0.5);
        if (g.p.y > 0.0) {
            float glow = saturate(1.0 + (d + width) / max(min(g.p.y, reach - width), 0.5));
            ring = max(ring, glow * glow);
        }
        result = over(result, paint(g.outline.rgb, g.outline.a * ring * g.color.a));
    }
    if (g.p.z > 0.0) {
        // One px to the right and down on the screen, in uv. Quads that turn take their shadow along.
        float2 px = (ddx(g.atlas_uv) + ddy(g.atlas_uv)) * min(g.p.z, reach);
        result = over(result, paint(g.outline.rgb, 0.6 * g.color.a * saturate(edge_px(g, -px) + 0.5)));
    }
    return result;
}
