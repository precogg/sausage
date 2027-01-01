// A post effect with all that one may have: the scene's light and depth, a texture of the game's own and its parameters. It gives
// `scene * mul + picture * add`, and blue where something was drawn.
#include "post_fx"

@slot(2) var picture: texture_2d<f32>;
@slot(2) var picture_sampler: sampler;

struct Params {
    mul: vec4f, // rgb: times the scene's light; w: blue where the scene has a surface
    add: vec4f, // rgb: times the picture; w: the level of its mipmaps that is read
    plus: vec4f, // rgb: on top
}
@slot(1) var<uniform> params: Params;

@fragment fn main(screen: ScreenIn) -> @location(0) vec4f {
    let uv = pane_uv(screen.at.xy);
    let here = scene_pixel(uv);
    let given = textureSampleLevel(picture, picture_sampler, uv, params.add.w);
    let solid = select(0.0, 1.0, depth_at(uv) > 0.0);
    return vec4f(here.rgb * params.mul.rgb + given.rgb * params.add.rgb + params.plus.rgb + vec3f(0.0, 0.0, solid * params.mul.w), here.a);
}
