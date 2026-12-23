// Pushed once per pass to uniform slot 0 of both stages. Must match SgFrame in packages/sdl3/csrc/renderer.c.
#ifdef VERTEX
#define UNIFORM_SPACE space1
#else
#define UNIFORM_SPACE space3
#endif

cbuffer Frame : register(b0, UNIFORM_SPACE) {
    float4x4 view_proj;
    float4x4 sun_view_proj;
    float4 eye;          // xyz: camera position
    float4 viewport;     // xy: size of the pane in px
    float4 sun_dir;      // xyz: toward the sun; w: shadow normal offset (m)
    float4 sun_color;    // rgb: linear, times energy; w: one shadow texel in uv
    float4 ambient;      // rgb: linear, times energy
    float4 sky;          // rgb: linear background, faintly reflected by every surface
};

float3 to_linear(float3 c) {
    return select(c <= 0.04045, c / 12.92, pow((c + 0.055) / 1.055, 2.4));
}

float3 to_srgb(float3 c) {
    return select(c <= 0.0031308, c * 12.92, 1.055 * pow(max(c, 0.0), 1.0 / 2.4) - 0.055);
}
