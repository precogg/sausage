// One color for each thing drawn: param_0..2 are its red, green and blue as in a paint program, and param_3 how much it
// shines by itself, for flames. tex_0 is laid over it.
#include "surface.hlsli"

float4 main(Surface s) : SV_Target0 {
    float3 own = pow(saturate(s.param.rgb), 2.2) * tex_0.Sample(smp_0, s.uv).rgb;
    float rim = 1 - saturate(dot(normalize(s.normal), normalize(eye.xyz - s.world)));
    float3 lit = light(s, own, 0.25) + own * rim * rim * 0.4;
    return float4(lerp(lit, own * (2.2 - rim), saturate(s.param.w)), 1);
}
