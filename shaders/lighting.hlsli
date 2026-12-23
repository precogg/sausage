// The built-in stylised light: one soft cel terminator band and a sunlit rim that separates figures from the ground,
// plus a flat ambient.
static const float PI = 3.14159265;
static const float CEL = 0.65;            // 0 = Lambert, 1 = a single soft terminator band
static const float RIM_STRENGTH = 0.45;
static const float GLOSS_SPOT = 1.3;      // toon highlight brightness
static const float GLOSS_SPOT_SIZE = 0.5; // 0..1: how large the highlight blob is

float sun_visible(Texture2D<float> map, SamplerComparisonState cmp, float3 world, float3 n) {
    float4 p = mul(sun_view_proj, float4(world + n * sun_dir.w, 1));
    float2 uv = float2(p.x, -p.y) * 0.5 + 0.5;
    if (any(uv < 0.0) || any(uv > 1.0) || p.z > 1.0) {
        return 1.0;
    }
    float lit = 0.0;
    for (int y = -1; y <= 1; y++) {
        for (int x = -1; x <= 1; x++) {
            lit += map.SampleCmpLevelZero(cmp, uv + float2(x, y) * sun_color.w, p.z);
        }
    }
    return lit / 9.0;
}

// shine: 0 for cloth and skin, up to 1 for glossy plastic.
float3 stylised_light(float3 albedo, float3 n, float3 v, float shine, float visible) {
    float3 l = sun_dir.xyz;
    float ndl = dot(n, l);
    float diffuse = lerp(saturate(ndl), smoothstep(-0.02, 0.2, ndl), CEL);
    float fresnel = pow(1.0 - saturate(dot(n, v)), 4.0);
    float rim = fresnel * smoothstep(-0.2, 0.5, ndl) * RIM_STRENGTH;
    float3 sun = diffuse * albedo + rim * lerp(albedo, 1.0, 0.4);
    if (shine > 0.0) {
        // A flat blob with a crisp edge, larger than a physical highlight so it reads from far away.
        float blinn = pow(saturate(dot(n, normalize(l + v))), lerp(80.0, 10.0, GLOSS_SPOT_SIZE));
        sun += PI * smoothstep(0.45, 0.55, blinn) * smoothstep(0.0, 0.1, ndl) * shine * GLOSS_SPOT;
    }
    // The sky's faint reflection on a rough surface. It lifts shadows toward the sky's colour.
    float3 sheen = sky.rgb * (0.021 + 0.045 * pow(1.0 - saturate(dot(n, v)), 3.0));
    return sun * sun_color.rgb * visible + albedo * ambient.rgb + sheen;
}
