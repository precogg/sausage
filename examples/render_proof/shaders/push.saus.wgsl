// A data effect as a game keeps a field with it: what the other target has, and a little more.
#include "data_fx"

@slot(0) var before: texture_2d<f32>;
@slot(0) var before_sampler: sampler;

struct Params { push: vec4f }
@slot(1) var<uniform> params: Params;

@fragment fn main(screen: ScreenIn) -> @location(0) vec4f {
    return textureSampleLevel(before, before_sampler, data_uv(screen.at.xy), 0.0) + params.push;
}
