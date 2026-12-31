// The soft edge of a shadow, the same for the sun's maps (shadow.part.saus.wgsl) and for those of lamps (lamp.part.saus.wgsl).
#include "frame"

const MAX_SHADOW_TAPS: i32 = 9;

// How far the filter reaches, in texels, and with how many taps to a side.
struct Softness {
    reach: f32,
    taps: i32,
}

// By Shadows.softness and by RenderQuality.shadows.
fn shadow_softness() -> Softness {
    let wide = frame.shadow.z + 1.0;
    // Low/Medium 2, High up to 9 taps to a side (Low sun uses a single hardware-bilinear tap).
    let most = select(2.0, f32(MAX_SHADOW_TAPS), frame.shadow.w > 2.5);
    let taps = clamp(i32(ceil(wide)), 2, i32(most));
    return Softness(min(wide, f32(taps)), taps);
}

// How much a texel counts that is so far from the middle, as a part of the filter's reach.
fn tap_weight(d: f32) -> f32 {
    return saturate(1.0 - d * d);
}

// How much light arrives at depth z, 0 to 1. `at` is the place in texels of the whole map, less a half; `corner` and `side`
// are the tile it may read, and `texel` one texel in uv.
// Every texel in reach counts by a smooth hill around the place, so an edge is a smooth slope wherever it lies on the texels.
// The sampler compares 2x2 of them at once and blends them, so a tap between two texels does the work of both.
fn filtered(map: texture_depth_2d, cmp: sampler_comparison, at: vec2f, corner: vec2f, side: f32, texel: vec2f, soft: Softness, z: f32) -> f32 {
    let base = floor(at);
    let f = at - base;
    let inv_reach = 1.0 / soft.reach;
    let max_pos = corner + side - 1.0;
    var lit = 0.0;
    var sum_y = 0.0;
    var sum_x = 0.0;
    for (var y = 0; y < soft.taps; y++) {
        let first_y = f32(2 * y + 1 - soft.taps);
        let dy = first_y - f.y;
        let ay = tap_weight(dy * inv_reach);
        let by = tap_weight((dy + 1.0) * inv_reach);
        let wy = ay + by;
        let py = (clamp(base.y + first_y + by / max(wy, 1e-5), corner.y, max_pos.y) + 0.5) * texel.y;
        sum_y += wy;
        var row = 0.0;
        var row_sum_x = 0.0;
        for (var x = 0; x < soft.taps; x++) {
            let first_x = f32(2 * x + 1 - soft.taps);
            let dx = first_x - f.x;
            let ax = tap_weight(dx * inv_reach);
            let bx = tap_weight((dx + 1.0) * inv_reach);
            let wx = ax + bx;
            let px = (clamp(base.x + first_x + bx / max(wx, 1e-5), corner.x, max_pos.x) + 0.5) * texel.x;
            row_sum_x += wx;
            row += wx * textureSampleCompareLevel(map, cmp, vec2f(px, py), z);
        }
        lit += wy * row;
        sum_x = row_sum_x;
    }
    return lit / (sum_x * sum_y);
}
