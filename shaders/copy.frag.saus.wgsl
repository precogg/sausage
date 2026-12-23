// A finished image into an sRGB texture: the values stay the same, and materials that sample it get linear light.
#include "common"

@slot(0) var image: texture_2d<f32>;
@slot(0) var image_smp: sampler;

@fragment fn main(@location(0) uv: vec2f) -> @location(0) vec4f {
    return vec4f(to_linear(textureSampleLevel(image, image_smp, uv, 0.0).rgb), 1.0);
}
