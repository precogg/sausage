// A debug line per instance (platform.DebugLine), its ends picked by the vertex id.
#define VERTEX
#include "frame.hlsli"

struct Line {
    float3 a : TEXCOORD0;
    float3 b : TEXCOORD1;
    float4 color : TEXCOORD2;
};
struct F {
    float4 color : TEXCOORD0;
    float4 clip : SV_Position;
};

F main(Line l, uint id : SV_VertexID) {
    F o;
    o.color = float4(to_linear(l.color.rgb) * l.color.a, l.color.a);
    o.clip = mul(view_proj, float4(id == 0 ? l.a : l.b, 1));
    return o;
}
