// Fills a pane before its scene, so an inset pane covers the one below it.
#include "frame.hlsli"

float4 main() : SV_Target0 {
    return float4(sky.rgb, 1);
}
