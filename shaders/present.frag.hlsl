// HDR scene to display: clamped, not graded. A filmic curve would go here.
#include "common.hlsli"

Texture2D scene : register(t0, space2);
SamplerState scene_smp : register(s0, space2);

float4 main(float2 uv : TEXCOORD0) : SV_Target0 {
    return float4(to_srgb(saturate(scene.SampleLevel(scene_smp, uv, 0).rgb)), 1);
}
