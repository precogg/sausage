// Whether a surface lies in the plane of the nearest one, so closely that the two fight over the pixel. All that do are added up.
@slot(0) var<uniform> who: vec4f; // as in fight_front.frag.saus.wgsl
@slot(0) var front: texture_depth_2d;

// What the positions of two things may be off by, as a part of the distance.
const ROUNDING: f32 = 4e-6;
// The GPU puts corners on a grid of 1/256 pixel, so a plane seen at a slant may be off by what its depth changes in that. Measured by
// case_fights_1 in examples/render_proof: all that flickers is told, and nothing that is ten times farther apart.
const GRID: f32 = 1.0 / 256.0;

fn fight_at(at: vec4f) -> vec4f {
    let slope = abs(dpdx(at.z)) + abs(dpdy(at.z));
    let nearest = textureLoad(front, vec2i(at.xy), 0);
    if nearest <= 0.0 || abs(at.z - nearest) > max(at.z, nearest) * ROUNDING + slope * GRID {
        discard;
    }
    // In whole numbers, which half floats hold exactly up to 2048.
    return vec4f(1.0, round(who.xy * 255.0), 0.0);
}
