// What a post effect on the Quest path reads, as colors that src/quest.blood can read back.
#include "post_fx"

struct Params { what: vec4f } // x: which of the four; yz: the corner that places are measured from; w: by how much they are enlarged
@slot(1) var<uniform> params: Params;

// The picture goes up in sRGB with 8 bits, so this gives back `digit` of 255 exactly.
fn shown(digit: u32) -> f32 { return to_linear(vec3f(f32(digit) / 255.0)).x; }

@fragment fn main(screen: ScreenIn) -> @location(0) vec4f {
    let uv = pane_uv(screen.at.xy);
    if params.what.x == 0.0 {
        // The depth in 24 bits.
        let d = u32(round(depth_at(uv) * 16777215.0));
        return vec4f(shown(d >> 16u), shown((d >> 8u) & 255u), shown(d & 255u), 1.0);
    }
    if params.what.x == 1.0 {
        // Red where nothing was drawn, and green elsewhere.
        return select(vec4f(0.0, 1.0, 0.0, 1.0), vec4f(1.0, 0.0, 0.0, 1.0), depth_at(uv) == 0.0);
    }
    if params.what.x == 2.0 {
        // How far the place is from a corner.
        return vec4f(saturate(abs(uv - params.what.yz) * params.what.w), 0.0, 1.0);
    }
    return scene_at(uv);
}
