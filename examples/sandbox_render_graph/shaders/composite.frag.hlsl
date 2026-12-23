// Scene plus glow, to display: a filmic curve, darker corners, sRGB.
Texture2D scene : register(t0, space2);
SamplerState scene_smp : register(s0, space2);
Texture2D glow : register(t1, space2);
SamplerState glow_smp : register(s1, space2);

cbuffer Mix : register(b0, space3) {
    float4 amount; // x: scene, y: glow, z: corners
};

float3 to_srgb(float3 c) {
    return select(c <= 0.0031308, c * 12.92, 1.055 * pow(max(c, 0.0), 1.0 / 2.4) - 0.055);
}

float4 main(float2 uv : TEXCOORD0) : SV_Target0 {
    float3 c = amount.x * scene.SampleLevel(scene_smp, uv, 0).rgb + amount.y * glow.SampleLevel(glow_smp, uv, 0).rgb;
    float2 off = uv - 0.5;
    c *= 1 - amount.z * smoothstep(0.1, 0.55, dot(off, off));
    c = c * (2.51 * c + 0.03) / (c * (2.43 * c + 0.59) + 0.14);
    return float4(to_srgb(saturate(c)), 1);
}
