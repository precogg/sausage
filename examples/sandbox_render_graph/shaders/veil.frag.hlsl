struct F {
    centroid float2 at : TEXCOORD0;
    centroid float strength : TEXCOORD1;
};

cbuffer Veil : register(b0, space3) {
    float4 veil; // x: opacity
};

float4 main(F f) : SV_Target0 {
    float folds = 0.75 + 0.25 * sin(f.at.x * 6.2831853 * 24);
    // Rounding can still take y past 1, and pow of a negative is NaN.
    float a = veil.x * f.strength * folds * pow(saturate(1 - f.at.y), 1.6);
    return float4(float3(0.03, 0.5, 0.56) * a, a);
}
