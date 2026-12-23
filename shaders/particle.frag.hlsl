// Particles and ribbons: a picture in a color, unlit, that thins out where it is about to cut into the scene.
#include "vfx.hlsli"
#include "particle_io.hlsli"

Texture2D<float> depth : register(t0, space2);
SamplerState depth_smp : register(s0, space2);
Texture2D tex : register(t1, space2);
SamplerState tex_smp : register(s1, space2);

float4 main(F f) : SV_Target0 {
    float4 color = f.color;
    if (f.how.y) {
        color.a *= saturate((metres_ahead(depth.Load(int3(f.clip.xy, 0))) - f.metres) / range.z);
        // And where it is about to pass through the camera.
        color.a *= saturate((f.metres - range.x) / range.z);
    }
    return blended(tex.Sample(tex_smp, f.uv), color, f.how.x);
}
