// Half of a Gaussian blur, along one axis.
Texture2D image : register(t0, space2);
SamplerState smp : register(s0, space2);

cbuffer Blur : register(b0, space3) {
    float4 along; // xy: one step, in uv
};

float4 main(float2 uv : TEXCOORD0) : SV_Target0 {
    float3 sum = 0;
    float total = 0;
    for (int i = -8; i <= 8; i++) {
        float w = exp(-i * i / 18.0);
        sum += w * image.SampleLevel(smp, uv + i * along.xy, 0).rgb;
        total += w;
    }
    return float4(sum / total, 1);
}
