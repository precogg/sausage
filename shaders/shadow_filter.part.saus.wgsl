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
    // Low 2, Medium 3, High up to 9 taps to a side.
    let most = select(select(3.0, 2.0, frame.shadow.w < 1.5), f32(MAX_SHADOW_TAPS), frame.shadow.w > 2.5);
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
    var where_x: array<f32, 9>;
    var where_y: array<f32, 9>;
    var much_x: array<f32, 9>;
    var much_y: array<f32, 9>;
    var sum = vec2f(0.0);
    for (var k = 0; k < soft.taps; k++) {
        let first = f32(2 * k + 1 - soft.taps);
        let d = first - f;
        let a = vec2f(tap_weight(d.x / soft.reach), tap_weight(d.y / soft.reach));
        let b = vec2f(tap_weight((d.x + 1.0) / soft.reach), tap_weight((d.y + 1.0) / soft.reach));
        let both = a + b;
        let place = clamp(base + first + b / max(both, vec2f(1e-5)), corner, corner + side - 1.0) + 0.5;
        where_x[k] = place.x * texel.x;
        where_y[k] = place.y * texel.y;
        much_x[k] = both.x;
        much_y[k] = both.y;
        sum += both;
    }
    var lit = 0.0;
    for (var y = 0; y < soft.taps; y++) {
        for (var x = 0; x < soft.taps; x++) {
            lit += much_x[x] * much_y[y] * textureSampleCompareLevel(map, cmp, vec2f(where_x[x], where_y[y]), z);
        }
    }
    return lit / (sum.x * sum.y);
}
