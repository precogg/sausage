// A curtain of light standing on the wave's front: a ring made from the vertex id alone.
#include "wave.hlsli"

struct F {
    centroid float2 at : TEXCOORD0; // x: around, y: up
    centroid float strength : TEXCOORD1;
    float4 clip : SV_Position;
};

static const float SEGMENTS = 128;

F main(uint id : SV_VertexID) {
    uint corner = id % 6;
    F o;
    o.at.x = (id / 6 + (corner == 1 || corner == 2 || corner == 4 ? 1 : 0)) / SEGMENTS;
    o.at.y = corner == 2 || corner == 4 || corner == 5 ? 1 : 0;
    float pulse = latest_pulse();
    float radius = (forward.w - pulse * PERIOD) * SPEED;
    float turn = o.at.x * 6.2831853;
    float2 ground = origin(pulse) + radius * float2(cos(turn), sin(turn));
    o.strength = smoothstep(0, 1.5, radius) * (1 - smoothstep(9, 14, radius));
    o.clip = project(float3(ground.x, lerp(-0.5, 3.4, o.at.y), ground.y));
    return o;
}
