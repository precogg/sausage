// Asks for more than a surface gets, to be refused.
#include "surface.hlsli"

cbuffer Extra : register(b2, UNIFORM_SPACE) {
    float4 extra;
};

float4 main(Surface s) : SV_Target0 {
    return extra;
}
