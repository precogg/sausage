// One quad per platform.GlyphQuad, in pixels from the top left. It slants and then turns about its middle.
#include "text_io.hlsli"

cbuffer Screen : register(b0, space1) {
    float2 screen_px;
};

struct Glyph {
    float4 rect : TEXCOORD0; // x, y, w, h before it slants and turns
    float2 bend : TEXCOORD1; // clockwise turn in radians, and how far to the right a pixel further up goes
    float4 uv : TEXCOORD2;
    float4 color : TEXCOORD3;
    float4 outline : TEXCOORD4;
    float2 times : TEXCOORD5;
    uint index : TEXCOORD6;
    float4 p : TEXCOORD7;
};
struct F {
    TextGlyph g;
    float4 clip : SV_Position;
};

F main(Glyph q, uint id : SV_VertexID) {
    static const float2 CORNERS[6] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 0 }, { 1, 1 }, { 0, 1 } };
    F o;
    o.g.glyph_uv = CORNERS[id];
    o.g.atlas_uv = lerp(q.uv.xy, q.uv.zw, CORNERS[id]);
    o.g.cell = q.uv;
    o.g.color = q.color;
    o.g.outline = q.outline;
    o.g.time = q.times.x;
    o.g.age = q.times.y;
    o.g.glyph_index = q.index;
    o.g.p = q.p;
    float2 at = (CORNERS[id] - 0.5) * q.rect.zw;
    at.x -= at.y * q.bend.y;
    float s = sin(q.bend.x), c = cos(q.bend.x);
    at = float2(at.x * c - at.y * s, at.x * s + at.y * c);
    float2 ndc = (q.rect.xy + q.rect.zw * 0.5 + at) / screen_px * 2.0 - 1.0;
    o.clip = float4(ndc.x, -ndc.y, 0, 1);
    return o;
}
