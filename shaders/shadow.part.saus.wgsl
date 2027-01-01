// The sun's shadow, for lighting.part.saus.wgsl.
#include "frame"
#include "shadow_filter"

@slot(0) var shadow_map: texture_depth_2d;
@slot(0) var shadow_cmp: sampler_comparison;

const SHADOW_TILE: f32 = 2048.0; // texels to the side of a cascade, SHADOW_SIZE in packages/render/src/pipelines.blood

// Where the shadow was last asked for. stylised_light needs the place too, for lamps and occlusion.
var<private> lit_world: vec4f; // w: 1 once there is one

// The cascade that shows what is so far ahead. Each ends farther off than the one before, so it is how many end before that place. It is no
// loop, as Mesa's llvmpipe never came out of one here.
fn cascade_of(metres: f32, last: i32) -> i32 {
    let past = select(vec3i(0), vec3i(1), vec3f(metres) >= frame.cascade_ends.xyz);
    return min(past.x + past.y + past.z, last);
}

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
    if frame.shadow.w < 1.5 {
        let lit = tile_visible_one(0, world, n);
        let over = 1.0 - (reach - metres) / max(reach * frame.shadow.y, 1e-4);
        if over <= 0.0 {
            return lit;
        }
        return mix(lit, 1.0, smoothstep(0.0, 1.0, over));
    }
    let last = i32(frame.shadow.x + 0.5) - 1;
    let i = cascade_of(metres, last);
    let begin = select(0.0, frame.cascade_ends[max(i - 1, 0)], i > 0);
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

// For fine cutouts: one bilinear comparison in the containing cascade, with
// the usual fade at the end of the last one. Keep the lighting position too.
fn sun_visible_fast(world: vec3f, n: vec3f) -> f32 {
    lit_world = vec4f(world, 1.0);
    if frame.shadow.x < 0.5 { return 1.0; }
    let reach = frame.cascade_ends.w;
    if reach == 0.0 { return tile_visible_one(0, world, n); }
    let metres = dot(world - frame.eye.xyz, frame.ahead.xyz);
    if metres >= reach { return 1.0; }
    let last = i32(frame.shadow.x + 0.5) - 1;
    let i = cascade_of(metres, last);
    let begin = select(0.0, frame.cascade_ends[max(i - 1, 0)], i > 0);
    let lit = tile_visible_one(i, world, n);
    if i < last { return lit; }
    let over = 1.0 - (reach - metres) / max((reach - begin) * frame.shadow.y, 1e-4);
    return mix(lit, 1.0, smoothstep(0.0, 1.0, over));
}

// The map around what the camera looks at. Nothing outside of it has a shadow.
fn one_map(world: vec3f, n: vec3f) -> f32 {
    if frame.shadow.w < 1.5 {
        let p = frame.cascades[0] * vec4f(world + n * frame.cascade_texels.x * 1.5, 1.0);
        if any(p.xy < vec2f(0.0)) || any(p.xy > vec2f(1.0)) || p.z > 1.0 {
            return 1.0;
        }
        let clamped = clamp(p.xy, frame.shadow_map.xy * 0.5, vec2f(1.0) - frame.shadow_map.xy * 0.5);
        return textureSampleCompareLevel(shadow_map, shadow_cmp, clamped, p.z);
    }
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

// One hardware-bilinear comparison tap inside tile `i`, clamped to the half-texel interior.
fn tile_visible_one(i: i32, world: vec3f, n: vec3f) -> f32 {
    let ndl = dot(n, frame.sun_dir.xyz);
    let out = frame.cascade_texels[i] * 1.5 * sqrt(saturate(1.0 - ndl * ndl));
    let p = frame.cascades[i] * vec4f(world + n * out, 1.0);
    let corner = vec2f(f32(i & 1), f32(i >> 1u)) * SHADOW_TILE;
    let at = p.xy / frame.shadow_map.xy;
    if any(at < corner) || any(at > corner + SHADOW_TILE) || p.z > 1.0 {
        return 1.0;
    }
    let clamped = clamp(at, corner + 0.5, corner + SHADOW_TILE - 0.5) * frame.shadow_map.xy;
    return textureSampleCompareLevel(shadow_map, shadow_cmp, clamped, p.z);
}

fn tile_visible(i: i32, world: vec3f, n: vec3f) -> f32 {
    // The last one on Medium, and on High those that the look has relaxed, use one hardware-bilinear comparison tap.
    if f32(i) >= frame.sun_color.w {
        return tile_visible_one(i, world, n);
    }
    let soft = shadow_softness();
    // A slanted surface comes nearer to the sun within the filter's reach. Out along its normal it clears that.
    let ndl = dot(n, frame.sun_dir.xyz);
    let out = frame.cascade_texels[i] * (soft.reach + 0.5) * sqrt(saturate(1.0 - ndl * ndl));
    let p = frame.cascades[i] * vec4f(world + n * out, 1.0);
    let corner = vec2f(f32(i & 1), f32(i >> 1u)) * SHADOW_TILE;
    let at = p.xy / frame.shadow_map.xy - 0.5;
    if any(at < corner - 0.5) || any(at > corner + SHADOW_TILE - 0.5) || p.z > 1.0 {
        return 1.0;
    }
    return filtered(shadow_map, shadow_cmp, at, corner, SHADOW_TILE, frame.shadow_map.xy, soft, p.z);
}
