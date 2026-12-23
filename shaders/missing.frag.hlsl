// Shown where a game's own surface is missing: bright stripes that nobody overlooks.
#include "surface.hlsli"

float4 main(Surface s) : SV_Target0 {
    bool odd = frac((s.world.x + s.world.y + s.world.z) * 2.0) < 0.5;
    return float4(odd ? float3(1.0, 0.0, 0.6) : float3(0.03, 0.0, 0.03), 1);
}
