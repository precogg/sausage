#include "mesh.hlsli"

struct F {
    float3 world : TEXCOORD0;
    float3 normal : TEXCOORD1;
    float2 uv : TEXCOORD2;
    float4 clip : SV_Position;
};

F main(Vertex v) {
    F o;
    skin(v);
    o.world = mul(model, float4(v.pos, 1)).xyz;
    o.normal = mul((float3x3)model, v.normal);
    o.uv = v.uv;
    o.clip = mul(view_proj, float4(o.world, 1));
    return o;
}
