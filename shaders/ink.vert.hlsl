// Ink outline: an inverted hull pushed out a constant number of pixels.
#include "mesh.hlsli"

static const float WIDTH_PX = 1.5;
// Figures further than this (m) get a thinner line, so distant crowds don't turn to ink.
static const float FULL_WIDTH_DISTANCE = 45.0;

struct F {
    float2 uv : TEXCOORD0;
    float4 clip : SV_Position;
};

F main(Vertex v, Instance i) {
    F o;
    skin(v, i);
    o.uv = v.uv;
    o.clip = mul(view_proj, float4(place(i, v.pos), 1));
    float2 dir = mul(view_proj, float4(rotate(i.rot, v.normal), 0)).xy;
    float len = length(dir);
    if (len > 1e-5) {
        float width = WIDTH_PX * clamp(FULL_WIDTH_DISTANCE / o.clip.w, 0.4, 1.0);
        o.clip.xy += dir / len * width * 2.0 / viewport.xy * o.clip.w;
    }
    return o;
}
