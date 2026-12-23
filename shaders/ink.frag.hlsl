// A darkened shade of the surface it outlines, so touching bodies of one colour still read as separate.
Texture2D base : register(t0, space2);
SamplerState base_smp : register(s0, space2);

float4 main(float2 uv : TEXCOORD0) : SV_Target0 {
    return float4(base.Sample(base_smp, uv).rgb * 0.3, 1);
}
