// Cold basalt with a violet sheen, or molten: bright along the rim, running down the sides.
// centroid: with multisampling, values read past a triangle's edge can blow up into NaN, which blurs into a hole.
struct F {
    centroid float3 normal : TEXCOORD0;
    centroid float rim : TEXCOORD1;
    centroid float heat : TEXCOORD2;
    centroid float shade : TEXCOORD3;
    centroid float below : TEXCOORD4;
    centroid float fade : TEXCOORD5;
};

float3 ember(float h) {
    float3 c = lerp(float3(0, 0, 0), float3(0.32, 0.015, 0.16), smoothstep(0.02, 0.25, h));
    c = lerp(c, float3(1.3, 0.12, 0.04), smoothstep(0.2, 0.55, h));
    return lerp(c, float3(3.2, 1.25, 0.2), smoothstep(0.5, 0.95, h));
}

float4 main(F f) : SV_Target0 {
    float moon = saturate(dot(f.normal, normalize(float3(-0.55, 0.7, 0.35))));
    float3 c = (0.12 + 0.88 * moon) * lerp(float3(0.018, 0.016, 0.05), float3(0.05, 0.045, 0.12), f.shade);
    bool top = f.normal.y > 0.5;
    float edge = top ? smoothstep(0.7, 0.95, f.rim) : 0;
    c += edge * float3(0.02, 0.022, 0.06);
    float flow = top ? 0.3 + 0.7 * edge : 0.7 * exp(-f.below * 1.6);
    c += ember(saturate(f.heat)) * flow;
    return float4(c * f.fade, 1);
}
