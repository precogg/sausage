// Pushed once per pass to uniform slot 0 of both stages. push_view in packages/render/src/view.blood writes it.
#include "common.hlsli"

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
