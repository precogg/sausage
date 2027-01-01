// A post effect that goes by a target of numbers: where the last mipmap of the field is 1, red and blue have changed places.
#include "post_fx"

@slot(2) var field: texture_2d<f32>;
@slot(2) var field_sampler: sampler;

@fragment fn main(screen: ScreenIn) -> @location(0) vec4f {
    let uv = pane_uv(screen.at.xy);
    let here = scene_at(uv);
    let much = textureSampleLevel(field, field_sampler, uv, f32(textureNumLevels(field) - 1u)).r;
    return mix(here, here.bgra, clamp(much, 0.0, 1.0));
}
