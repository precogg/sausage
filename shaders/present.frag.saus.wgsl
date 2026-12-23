// HDR scene to display: clamped, not graded. A filmic curve would go here.
#include "common"

@slot(0) var scene: texture_2d<f32>;
@slot(0) var scene_smp: sampler;

@fragment fn main(@location(0) uv: vec2f) -> @location(0) vec4f {
    return vec4f(to_srgb(saturate(textureSampleLevel(scene, scene_smp, uv, 0.0).rgb)), 1.0);
}
