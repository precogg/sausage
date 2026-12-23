// The built-in light on a pattern: param.rgb and white, in inst.x stripes across uv.
#include "surface.hlsli"

float4 main(Surface s) : SV_Target0 {
    float3 c = frac(s.uv.y * s.inst.x) < 0.5 ? s.param.rgb : float3(0.9, 0.9, 0.9);
    return float4(light(s, c, p.x), 1);
}
