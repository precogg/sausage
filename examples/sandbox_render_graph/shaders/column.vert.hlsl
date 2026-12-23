// One hexagonal column per instance, thrown up and heated as the wave passes.
#include "wave.hlsli"

struct V {
    float3 at : TEXCOORD0;     // y: 0 foot, 1 top
    float3 normal : TEXCOORD1;
    float rim : TEXCOORD2;     // 1 at the edge of the top face
    float4 column : TEXCOORD3; // x, z, resting height, shade
};
struct F {
    centroid float3 normal : TEXCOORD0;
    centroid float rim : TEXCOORD1;
    centroid float heat : TEXCOORD2;
    centroid float shade : TEXCOORD3;
    centroid float below : TEXCOORD4; // distance down from the top
    centroid float fade : TEXCOORD5;
    float4 clip : SV_Position;
};

F main(V v) {
    float2 wave = disturb(v.column.xy);
    float top = v.column.z + wave.x;
    float3 world = float3(v.at.x + v.column.x, lerp(-4.0, top, v.at.y), v.at.z + v.column.y);
    F o;
    o.normal = v.normal;
    o.rim = v.rim;
    o.heat = wave.y;
    o.shade = v.column.w;
    o.below = top - world.y;
    o.fade = saturate(1.15 - length(v.column.xy) / 15.0);
    o.clip = project(world);
    return o;
}
