// A unit cube generated from the vertex id and placed per instance by a platform.DrawBox.
#define VERTEX
#include "frame.hlsli"

struct Box {
    float3 pos : TEXCOORD0;
    float4 rot : TEXCOORD1;
    float3 half_size : TEXCOORD2;
    float4 color : TEXCOORD3;
};
struct F {
    float3 world : TEXCOORD0;
    float3 normal : TEXCOORD1;
    float3 color : TEXCOORD2;
    float4 clip : SV_Position;
};

float3 rotate(float4 q, float3 v) {
    return v + 2.0 * cross(q.xyz, cross(q.xyz, v) + q.w * v);
}

F main(Box b, uint id : SV_VertexID) {
    static const float2 CORNERS[6] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, -1 }, { 1, 1 }, { -1, 1 } };
    uint face = id / 6;
    uint axis = face >> 1;
    float side = (face & 1) ? 1.0 : -1.0;
    float2 c = CORNERS[id % 6];
    c.x *= side; // keep every face counter-clockwise seen from outside
    float3 n = side * float3(axis == 0, axis == 1, axis == 2);
    float3 p = axis == 0 ? float3(side, c.x, c.y) : axis == 1 ? float3(c.y, side, c.x) : float3(c.x, c.y, side);
    F o;
    o.world = b.pos + rotate(b.rot, p * b.half_size);
    o.normal = rotate(b.rot, n);
    o.color = to_linear(b.color.rgb);
    o.clip = mul(view_proj, float4(o.world, 1));
    return o;
}
