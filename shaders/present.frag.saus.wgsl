// HDR scene to display: clamped, not graded. A filmic curve would go here.
#include "common"

@slot(0) var<uniform> background: vec4f;

@each_view @slot(0) var scene: texture_2d<f32>;
@slot(0) var scene_smp: sampler;

@fragment fn main(@location(0) uv: vec2f) -> @location(0) vec4f {
    let c = textureSampleLevel(scene, scene_smp, uv, 0.0);
    if background.a > 0.0 { return vec4f(to_srgb(saturate(c.rgb)), 1.0); }
    // The UI blends premultiplied display colors. Undo coverage before the nonlinear transfer.
    return vec4f(to_srgb(saturate(c.rgb / max(c.a, 1e-6))) * c.a, c.a);
}
