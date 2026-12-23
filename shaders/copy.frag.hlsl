// A finished image into an sRGB texture: the values stay the same, and materials that sample it get linear light.
#include "common.hlsli"

Texture2D image : register(t0, space2);
SamplerState image_smp : register(s0, space2);

float4 main(float2 uv : TEXCOORD0) : SV_Target0 {
    return float4(to_linear(image.SampleLevel(image_smp, uv, 0).rgb), 1);
}
