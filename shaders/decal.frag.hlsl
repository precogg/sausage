// Paints what the scene's depth says is inside the box. The picture lies on the box's xz plane, its top toward -z.
#include "vfx.hlsli"
#include "decal_io.hlsli"

Texture2D<float> depth : register(t0, space2);
SamplerState depth_smp : register(s0, space2);
Texture2D tex : register(t1, space2);
SamplerState tex_smp : register(s1, space2);

float3 seen(int2 px) {
    return world_at(px + 0.5, metres_ahead(depth.Load(int3(px, 0))));
}

// Of the two neighbours on an axis, the nearer one is on the same surface. Outside of the pane there is none.
float3 slope(float3 here, int2 px, int2 to) {
    if (any(px + to >= int2(pane.xy + pane.zw))) return here - seen(px - to);
    if (any(px - to < int2(pane.xy)) || any(px - to < 0)) return seen(px + to) - here;
    float3 on = seen(px + to) - here;
    float3 back = here - seen(px - to);
    return dot(on, on) < dot(back, back) ? on : back;
}

float4 main(F f) : SV_Target0 {
    int2 px = int2(f.clip.xy);
    float raw = depth.Load(int3(px, 0));
    float4 unturn = float4(-f.rot.xyz, f.rot.w);
    float3 here = world_at(px + 0.5, metres_ahead(raw));
    float3 at = rotate(unturn, here - f.pos) / (2.0 * f.half_size);
    // The sky has no surface to paint on.
    if (raw >= 1.0 || any(abs(at) > 0.5)) discard;

    float3 n = normalize(cross(slope(here, px, int2(0, 1)), slope(here, px, int2(1, 0))));
    // On a surface that is steeper to the box than `normal_fade` the picture would be a smear.
    float facing = abs(dot(n, rotate(f.rot, float3(0, 1, 0))));
    float fade = smoothstep(f.normal_fade, min(f.normal_fade + 0.25, 1.001), facing);
    // It thins out toward the top and bottom of the box, so that no hard line shows where a slope leaves it.
    fade *= saturate((0.5 - abs(at.y)) * 10.0);

    // The gradients would jump at the edges of things, so the level is that of a flat floor.
    float2 uv = lerp(f.uv.xy, f.uv.zw, at.xz + 0.5);
    float4 color = f.color;
    color.a *= fade;
    return blended(tex.SampleLevel(tex_smp, uv, 0), color, f.blend);
}
