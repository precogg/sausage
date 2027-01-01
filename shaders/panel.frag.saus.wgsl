// See panel.vert. The picture below it has display values already, so a see-through panel is laid over those, and not in linear light.
#include "common"

@slot(0) var image: texture_2d<f32>;
@slot(0) var image_smp: sampler;

@fragment fn main(@location(0) uv: vec2f, @location(1) @interpolate(flat) see_through: f32) -> @location(0) vec4f {
    let c = textureSampleLevel(image, image_smp, uv, 0.0);
    let a = select(1.0, saturate(c.a), see_through > 0.0);
    return vec4f(to_srgb(c.rgb) * a, a);
}
