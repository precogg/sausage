#include "frame.hlsli"
#include "lighting.hlsli"

Texture2D<float> shadow_map : register(t0, space2);
SamplerComparisonState shadow_cmp : register(s0, space2);

float4 main(float3 world : TEXCOORD0, float3 normal : TEXCOORD1, float3 color : TEXCOORD2) : SV_Target0 {
    float3 n = normalize(normal);
    float3 v = normalize(eye.xyz - world);
    return float4(stylised_light(color, n, v, 0.0, sun_visible(shadow_map, shadow_cmp, world, n)), 1);
}
