// A rounded, bordered, optionally textured quad. Colours are sRGB and stay so: the target holds display values.
// The output is premultiplied, so a translucent fill never shows through its border.
#define UNIFORM_SPACE space3
cbuffer Batch : register(b0, UNIFORM_SPACE) {
    uint tex_is_linear; // the sampler already decoded sRGB
};

Texture2D tex : register(t0, space2);
SamplerState tex_smp : register(s0, space2);

float4 main(
    float2 local : TEXCOORD0, float2 uv : TEXCOORD1, nointerpolation float2 half_size : TEXCOORD2,
    nointerpolation float4 fill : TEXCOORD3, nointerpolation float4 border : TEXCOORD4,
    nointerpolation float2 shape : TEXCOORD5) : SV_Target0 {
    float4 t = tex.Sample(tex_smp, uv);
    if (tex_is_linear) {
        t.rgb = select(t.rgb <= 0.0031308, t.rgb * 12.92, 1.055 * pow(max(t.rgb, 0.0), 1.0 / 2.4) - 0.055);
    }
    fill *= t;

    float radius = shape.y;
    float2 q = abs(local) - half_size + radius;
    float edge = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - radius; // px outside the shape
    float in_border = shape.x > 0.0 ? saturate(edge + shape.x + 0.5) : 0.0;
    float4 color = lerp(float4(fill.rgb * fill.a, fill.a), float4(border.rgb * border.a, border.a), in_border);
    // Square quads keep the rasteriser's hard edge, so neighbours that share one leave no seam.
    return color * (radius > 0.0 ? saturate(0.5 - edge) : 1.0);
}
