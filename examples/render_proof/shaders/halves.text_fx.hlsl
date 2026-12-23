// Red on the left and p3 of blue on the right: shows that a text effect gets its coordinates and parameters.
#include "text_fx.hlsli"

float4 main(TextGlyph g) : SV_Target0 {
    return paint(g.glyph_uv.x < 0.5 ? float3(1, 0, 0) : float3(0, 0, g.p.w), 1);
}
