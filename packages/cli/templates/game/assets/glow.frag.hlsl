// The hero's picture in the light of the scene, with edges that glow while it has energy (param_0 in game.blood).
#include "surface.hlsli"

static const float3 GLOW = float3(1.0, 0.75, 0.2);

float4 main(Surface s) : SV_Target0 {
    float3 lit = light(s, tex_0.Sample(smp_0, s.uv).rgb, 0.3);
    float edge = 1 - saturate(dot(normalize(s.normal), normalize(eye.xyz - s.world)));
    return float4(lit + GLOW * edge * edge * s.param.x, 1);
}
