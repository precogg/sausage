// The built-in mesh surface: a base colour texture under the stylised light.
#include "surface.hlsli"

float4 main(Surface s) : SV_Target0 {
    return float4(light(s, tex_0.Sample(smp_0, s.uv).rgb, p.x), 1);
}
