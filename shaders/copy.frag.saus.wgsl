// A finished image into an sRGB texture: the values stay the same, and materials that sample it get linear light.
#include "common"

@slot(0) var image: texture_2d<f32>;
@slot(0) var image_smp: sampler;

@fragment fn main(@location(0) uv: vec2f) -> @location(0) vec4f {
    // A sampled picture has straight alpha, like one loaded from a file.
    let c = textureSampleLevel(image, image_smp, uv, 0.0);
    return vec4f(to_linear(saturate(c.rgb / max(c.a, 1e-6))), c.a);
}
