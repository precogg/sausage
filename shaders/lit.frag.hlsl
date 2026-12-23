// The built-in mesh surface: a base colour texture under the stylised light.
#include "frame.hlsli"
#include "lighting.hlsli"

// Matches SgSurface in packages/sdl3/csrc/renderer.c.
cbuffer Surface : register(b1, UNIFORM_SPACE) {
    float shine; // MaterialDesc.p0
};

Texture2D<float> shadow_map : register(t0, space2);
SamplerComparisonState shadow_cmp : register(s0, space2);
Texture2D base : register(t1, space2);
SamplerState base_smp : register(s1, space2);

float4 main(float3 world : TEXCOORD0, float3 normal : TEXCOORD1, float2 uv : TEXCOORD2) : SV_Target0 {
    float3 n = normalize(normal);
    float3 v = normalize(eye.xyz - world);
    float3 albedo = base.Sample(base_smp, uv).rgb;
    return float4(stylised_light(albedo, n, v, shine, sun_visible(shadow_map, shadow_cmp, world, n)), 1);
}
