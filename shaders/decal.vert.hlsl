// The box of a platform.DrawDecal, seen from inside so that the camera may stand in it.
#define VERTEX
#include "vfx.hlsli"
#include "decal_io.hlsli"

struct Decal {
    float3 pos : TEXCOORD0;
    float4 rot : TEXCOORD1;
    float3 half_size : TEXCOORD2;
    float4 uv : TEXCOORD3;
    float4 color : TEXCOORD4;
    float normal_fade : TEXCOORD5;
    uint blend : TEXCOORD6;
};

F main(Decal d, uint id : SV_VertexID) {
    static const float2 CORNERS[6] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, -1 }, { 1, 1 }, { -1, 1 } };
    uint face = id / 6;
    uint axis = face >> 1;
    float side = (face & 1) ? 1.0 : -1.0;
    float2 c = CORNERS[id % 6];
    c.x *= side; // keep every face counter-clockwise seen from outside
    float3 p = axis == 0 ? float3(side, c.x, c.y) : axis == 1 ? float3(c.y, side, c.x) : float3(c.x, c.y, side);
    F o;
    o.pos = d.pos;
    o.rot = d.rot;
    o.half_size = d.half_size;
    o.uv = d.uv;
    o.color = float4(to_linear(d.color.rgb), d.color.a);
    o.normal_fade = d.normal_fade;
    o.blend = d.blend;
    o.clip = mul(view_proj, float4(d.pos + rotate(d.rot, p * d.half_size), 1));
    // The far side of a box that reaches past the camera's range still has to cover its pixels.
    o.clip.z = min(o.clip.z, o.clip.w * 0.999999);
    return o;
}
