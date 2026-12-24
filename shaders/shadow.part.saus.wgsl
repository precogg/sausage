// The sun's shadow, for lighting.part.saus.wgsl.
#include "frame"

@slot(0) var shadow_map: texture_depth_2d;
@slot(0) var shadow_cmp: sampler_comparison;

const SHADOW_TILE: f32 = 2048.0; // texels to the side of a cascade, SHADOW_SIZE in packages/render/src/pipelines.blood
const MAX_SHADOW_TAPS: i32 = 9;

// Where the shadow was last asked for. stylised_light needs the place too, for lamps and occlusion.
var<private> lit_world: vec4f; // w: 1 once there is one

// How much of the sun arrives at a place whose surface looks along n: 0 to 1. Contact shadows are apart, in occlusion_at.
fn sun_visible(world: vec3f, n: vec3f) -> f32 {
    lit_world = vec4f(world, 1.0);
    if frame.shadow.x < 0.5 {
        return 1.0;
    }
    let reach = frame.cascade_ends.w;
    if reach == 0.0 {
        return one_map(world, n);
    }
    let metres = dot(world - frame.eye.xyz, frame.ahead.xyz);
    if metres >= reach {
        return 1.0;
    }
    let last = i32(frame.shadow.x + 0.5) - 1;
    var i = 0;
    var begin = 0.0;
    while i < last && metres >= frame.cascade_ends[i] {
        begin = frame.cascade_ends[i];
        i++;
    }
    let end = frame.cascade_ends[i];
    let lit = tile_visible(i, world, n);
    let over = 1.0 - (end - metres) / max((end - begin) * frame.shadow.y, 1e-4);
    if over <= 0.0 {
        return lit;
    }
    var next = 1.0;
    if i < last {
        next = tile_visible(i + 1, world, n);
    }
    return mix(lit, next, smoothstep(0.0, 1.0, over));
}

// The map around what the camera looks at. Nothing outside of it has a shadow.
fn one_map(world: vec3f, n: vec3f) -> f32 {
    if frame.shadow.z >= 2.5 {
        return tile_visible(0, world, n);
    }
    let p = frame.cascades[0] * vec4f(world + n * frame.cascade_texels.x * 2.0, 1.0);
    if any(p.xy < vec2f(0.0)) || any(p.xy > vec2f(1.0)) || p.z > 1.0 {
        return 1.0;
    }
    let step = frame.shadow_map.xy * (min(frame.shadow.z, 1.5) / 1.5);
    var lit = 0.0;
    for (var y = -1; y <= 1; y++) {
        for (var x = -1; x <= 1; x++) {
            lit += textureSampleCompareLevel(shadow_map, shadow_cmp, p.xy + vec2f(f32(x), f32(y)) * step, p.z);
        }
    }
    lit /= 9.0;
    // The wide filter comes in bit by bit, so that a look can go over into a softer one.
    let wider = frame.shadow.z - 1.5;
    if wider <= 0.0 {
        return lit;
    }
    return mix(lit, tile_visible(0, world, n), wider);
}

// How much a texel counts that is so far from the middle, as a part of the filter's reach.
fn tap_weight(d: f32) -> f32 {
    return saturate(1.0 - d * d);
}

// Every texel in reach counts by a smooth hill around the place, so an edge is a smooth slope wherever it lies on the texels.
// The sampler compares 2x2 of them at once and blends them, so a tap between two texels does the work of both.
fn tile_visible(i: i32, world: vec3f, n: vec3f) -> f32 {
    let wide = frame.shadow.z + 1.0;
    // Low 2, Medium 3, High up to 9 taps to a side.
    let most = select(select(3.0, 2.0, frame.shadow.w < 1.5), f32(MAX_SHADOW_TAPS), frame.shadow.w > 2.5);
    let taps = clamp(i32(ceil(wide)), 2, i32(most));
    let reach = min(wide, f32(taps));

    // A slanted surface comes nearer to the sun within the filter's reach. Out along its normal it clears that.
    let ndl = dot(n, frame.sun_dir.xyz);
    let out = frame.cascade_texels[i] * (reach + 0.5) * sqrt(saturate(1.0 - ndl * ndl));
    let p = frame.cascades[i] * vec4f(world + n * out, 1.0);
    let corner = vec2f(f32(i & 1), f32(i >> 1u)) * SHADOW_TILE;
    let at = p.xy / frame.shadow_map.xy - 0.5;
    if any(at < corner - 0.5) || any(at > corner + SHADOW_TILE - 0.5) || p.z > 1.0 {
        return 1.0;
    }

    let base = floor(at);
    let f = at - base;
    var where_x: array<f32, 9>;
    var where_y: array<f32, 9>;
    var much_x: array<f32, 9>;
    var much_y: array<f32, 9>;
    var sum = vec2f(0.0);
    for (var k = 0; k < taps; k++) {
        let first = f32(2 * k + 1 - taps);
        let d = first - f;
        let a = vec2f(tap_weight(d.x / reach), tap_weight(d.y / reach));
        let b = vec2f(tap_weight((d.x + 1.0) / reach), tap_weight((d.y + 1.0) / reach));
        let both = a + b;
        let place = clamp(base + first + b / max(both, vec2f(1e-5)), corner, corner + SHADOW_TILE - 1.0) + 0.5;
        where_x[k] = place.x * frame.shadow_map.x;
        where_y[k] = place.y * frame.shadow_map.y;
        much_x[k] = both.x;
        much_y[k] = both.y;
        sum += both;
    }
    var lit = 0.0;
    for (var y = 0; y < taps; y++) {
        for (var x = 0; x < taps; x++) {
            lit += much_x[x] * much_y[y] * textureSampleCompareLevel(shadow_map, shadow_cmp, vec2f(where_x[x], where_y[y]), p.z);
        }
    }
    return lit / (sum.x * sum.y);
}
