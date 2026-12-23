// The camera and the shock wave, for the vertex shaders of the scene pass.
#pragma once

cbuffer Scene : register(b0, space1) {
    float4 eye;     // w: width over height
    float4 right;   // w: tangent of half the vertical field of view
    float4 up;      // w: how far columns jump, 1 is normal
    float4 forward; // w: seconds
};

static const float PERIOD = 2.4;
static const float SPEED = 7.0;
static const float NEAR = 0.5;
static const float FAR = 80.0;

float4 project(float3 world) {
    float3 v = world - eye.xyz;
    float depth = dot(v, forward.xyz);
    return float4(dot(v, right.xyz) / (right.w * eye.w), dot(v, up.xyz) / right.w, FAR / (FAR - NEAR) * (depth - NEAR), depth);
}

// Every pulse starts somewhere else; the first in the middle.
float2 origin(float pulse) {
    return pulse < 0.5 ? float2(0, 0) : 4.5 * float2(cos(pulse * 2.4), sin(pulse * 2.4));
}

float latest_pulse() { return floor(forward.w / PERIOD); }

// x: how far up, y: how hot. Sums the two pulses that can still be felt.
float2 disturb(float2 at) {
    float2 sum = 0;
    for (int i = 0; i < 2; i++) {
        float pulse = latest_pulse() - i;
        if (pulse < 0) break;
        float since = forward.w - pulse * PERIOD - distance(at, origin(pulse)) / SPEED;
        if (since <= 0) continue;
        sum += float2(1.9 * sin(since * 7.5) * exp(-since * 3.0), smoothstep(0, 0.12, since) * exp(-since * 2.0));
    }
    return float2(sum.x * up.w, sum.y);
}
