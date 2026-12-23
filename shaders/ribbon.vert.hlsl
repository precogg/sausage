// A platform.DrawRibbonVert; the renderer makes triangles of the strips.
#define VERTEX
#include "vfx.hlsli"
#include "particle_io.hlsli"

cbuffer Span : register(b1, UNIFORM_SPACE) {
    uint2 how; // as in particle_io.hlsli
};

struct Vert {
    float3 pos : TEXCOORD0;
    float2 uv : TEXCOORD1;
    float4 color : TEXCOORD2;
};

F main(Vert v) {
    F o;
    o.uv = v.uv;
    o.color = float4(to_linear(v.color.rgb), v.color.a);
    o.how = how;
    o.clip = mul(view_proj, float4(v.pos, 1));
    o.metres = o.clip.w;
    return o;
}
