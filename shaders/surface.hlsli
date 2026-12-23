// Include this first in a surface shader, a fragment shader for meshes, and write
//
//     float4 main(Surface s) : SV_Target0
//
// The result is linear, before the display curve. A file x.frag.hlsl in a game's assets/ is cooked by itself; hand what
// platform.Assets.read gives to platform.Render.add_surface. The declarations below are the whole interface: add no
// resources of your own.
#include "frame.hlsli"
#include "lighting.hlsli"
#include "mesh_io.hlsli"

// The MaterialDesc.
cbuffer Material : register(b1, UNIFORM_SPACE) {
    float4 p; // p0..p3
    uint flags;
};

Texture2D<float> shadow_map : register(t0, space2);
SamplerComparisonState shadow_cmp : register(s0, space2);
// White where the material names no texture. They sample as linear light unless loaded with srgb off.
Texture2D tex_0 : register(t1, space2); // the outline is a darker shade of this one
SamplerState smp_0 : register(s1, space2);
Texture2D tex_1 : register(t2, space2);
SamplerState smp_1 : register(s2, space2);
Texture2D tex_2 : register(t3, space2);
SamplerState smp_2 : register(s3, space2);
Texture2D tex_3 : register(t4, space2);
SamplerState smp_3 : register(s4, space2);

// The built-in light on a colour of the shader's choosing.
float3 light(Surface s, float3 albedo, float shine) {
    float3 n = normalize(s.normal);
    return stylised_light(albedo, n, normalize(eye.xyz - s.world), shine, sun_visible(shadow_map, shadow_cmp, s.world, n));
}
