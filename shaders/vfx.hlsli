// What the decal and particle passes share. `push_lens` in packages/render/src/pass_vfx.blood writes the cbuffer.
#include "common.hlsli"

#ifdef VERTEX
#define UNIFORM_SPACE space1
#else
#define UNIFORM_SPACE space3
#endif

cbuffer Lens : register(b0, UNIFORM_SPACE) {
    float4x4 view_proj;
    float4 eye;
    float4 right; // xyz: at one metre ahead, from the middle of the pane to its right edge
    float4 up;    // the same, to its top edge
    float4 ahead; // length 1
    float4 pane;  // x, y, width and height, px
    float4 range; // near, far, and the depth (m) over which soft particles fade
};

#ifndef VERTEX
// How far ahead of the camera, along `ahead`, something of that depth is.
float metres_ahead(float depth) {
    return range.x * range.y / (range.y - depth * (range.y - range.x));
}

float3 world_at(float2 px, float metres) {
    float2 at = (px - pane.xy) / pane.zw * 2.0 - 1.0;
    return eye.xyz + (ahead.xyz + right.xyz * at.x - up.xyz * at.y) * metres;
}

// `platform.VfxBlend`, all with one blend state: the result is premultiplied, and adds light where its alpha is 0.
float4 blended(float4 texel, float4 color, uint blend) {
    float3 rgb = texel.rgb * color.rgb * color.a;
    if (blend != 1) rgb *= texel.a;
    return float4(rgb, blend == 2 ? 0.0 : texel.a * color.a);
}
#endif
