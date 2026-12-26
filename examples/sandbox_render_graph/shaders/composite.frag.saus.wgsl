// Scene plus glow, to display: a filmic curve, darker corners, sRGB.
#include "common"

struct Mix {
    amount: vec4f, // x: scene, y: glow, z: corners
}

@slot(0) var<uniform> mixing: Mix;
@slot(0) var scene: texture_2d<f32>;
@slot(0) var scene_smp: sampler;
@slot(1) var glow: texture_2d<f32>;
@slot(1) var glow_smp: sampler;

@fragment fn main(@location(0) uv: vec2f) -> @location(0) vec4f {
    let amount = mixing.amount;
    var c = amount.x * textureSampleLevel(scene, scene_smp, uv, 0.0).rgb + amount.y * textureSampleLevel(glow, glow_smp, uv, 0.0).rgb;
    let off = uv - 0.5;
    c *= 1.0 - amount.z * smoothstep(0.1, 0.55, dot(off, off));
    c = c * (2.51 * c + 0.03) / (c * (2.43 * c + 0.59) + 0.14);
    return vec4f(to_srgb(saturate(c)), 1.0);
}
