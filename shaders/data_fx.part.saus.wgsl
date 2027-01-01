// Include this in a data effect, a fragment shader that fills a target of numbers, and write
//
//     @slot(0) var before: texture_2d<f32>;
//     @slot(0) var before_sampler: sampler;
//     @fragment fn main(screen: ScreenIn) -> @location(0) vec4f {
//         return textureLoad(before, vec2i(screen.at.xy), 0) * 0.99;
//     }
//
// There is no camera and no scene. A target keeps as many numbers as its format has, the first ones; R8 and Rg8 keep 0 to 1. A
// file x.saus.wgsl in a game's assets/ is cooked by itself, and including this part is what makes it a data effect. Hand what
// platform.Assets.read gives to platform.Render.add_data_fx, and draw with render_shader_to (ADR 0117). It cannot read the target
// that it fills: swap two.
//
// Of your own it may have up to 4 textures, in slots 0 to 3, and one block of up to 16 vec4f:
//
//     struct Params { push: vec4f }
//     @slot(1) var<uniform> params: Params;
#include "screen_in"

struct DataTarget {
    size: vec4f, // xy: of the target, in texels; zw: one of them in uv
}

@slot(0) var<uniform> data_target: DataTarget;

// Where in the target a texel is, 0 to 1 from its top left: `data_uv(screen.at.xy)`.
fn data_uv(px: vec2f) -> vec2f { return px * data_target.size.zw; }
