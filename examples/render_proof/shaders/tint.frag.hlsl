// A game's own unlit surface. It reads one texture slot out of order, a parameter, a flag bit and the instance values.
#include "surface.hlsli"

float4 main(Surface s) : SV_Target0 {
    float3 c = tex_3.Sample(smp_3, s.uv2).rgb * s.param.rgb * p.y;
    if (flags & 256) c = c.bgr;
    return float4(s.inst.x == 7 ? c : float3(0, 0, 0), 1);
}
