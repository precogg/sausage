// Keeps what is bright enough to glow.
Texture2D scene : register(t0, space2);
SamplerState smp : register(s0, space2);

float4 main(float2 uv : TEXCOORD0) : SV_Target0 {
    float3 c = scene.SampleLevel(smp, uv, 0).rgb;
    return float4(c * smoothstep(0.35, 1.2, max(c.r, max(c.g, c.b))), 1);
}
