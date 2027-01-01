// The lamps of platform.PointLight, for lighting.part.saus.wgsl.
#include "frame"
#include "shadow_filter"

// The shadow maps of the lamps that have one (ADR 0098): places of 3x2 tiles, two of them side by side. One white texel where no
// lamp has a shadow. packages/render/src/lamp_shadows.blood draws them, and has the same numbers and faces.
@slot(7) var lamp_map: texture_depth_2d;
@slot(7) var lamp_cmp: sampler_comparison;

const LAMP_NEAR: f32 = 0.05;      // m; nothing nearer to a lamp is in its map
const LAMP_ROOM: f32 = 0.9609375; // the part of a map that a face or a cone takes; the rest is for the filter

// What faces a lamp squarely has no slope to be biased by. A thousandth of the way is more than what is lost in rounding.
const LAMP_NEARER: f32 = 0.999;

const LAMP_CEL: f32 = 0.5;       // as CEL of the sun, but softer: what is near a lamp is lit from many sides of it
const LAMP_SIZE_SQ: f32 = 0.04;  // a lamp is a ball of 20 cm, so that nothing at it is endlessly bright

// What arrives at a place from one lamp, and from where. `amount` is 1 a metre before a lamp of energy 1.
struct LampRay {
    to: vec3f,
    amount: f32,
}

// It falls with a power of the distance, the lamp's own (`shape.x`, 2 unless the game said otherwise), and is eased down to
// nothing at the radius.
fn lamp_ray(i: u32, world: vec3f) -> LampRay {
    let place = frame.lamps[i].place;
    let away = place.xyz - world;
    let sq = dot(away, away);
    let part = sq / (place.w * place.w);
    if part >= 1.0 {
        return LampRay(vec3f(0.0), 0.0);
    }
    let to = away * inverseSqrt(max(sq, 1e-8));
    var amount = (1.0 - part * part) * (1.0 - part * part) / (sq + LAMP_SIZE_SQ);
    let power = frame.lamps[i].shape.x;
    if power != 2.0 {
        amount = (1.0 - part * part) * (1.0 - part * part) * pow(sq + LAMP_SIZE_SQ, -0.5 * power);
    }
    let toward = frame.lamps[i].toward;
    if toward.w > -1.5 {
        let cone = saturate((dot(-to, toward.xyz) - toward.w) / (frame.lamps[i].color.w - toward.w));
        amount *= cone * cone * (3.0 - 2.0 * cone);
    }
    return LampRay(to, amount);
}

// How much of the light of a lamp arrives at a place whose surface looks along n: 1 for all of it, also where the lamp has no shadow.
fn lamp_visible(i: u32, world: vec3f, n: vec3f) -> f32 {
    let shape = frame.lamps[i].shape;
    if shape.z == 0.0 {
        return 1.0;
    }
    let size = vec2f(textureDimensions(lamp_map));
    let tile = size.x / 6.0;
    let place = u32(abs(shape.z)) - 1u;
    var corner = vec2f(f32(place & 1u) * 3.0, f32(place >> 1u) * 2.0) * tile;
    let soft = shadow_softness();
    let off = world - frame.lamps[i].place.xyz;
    var side = tile;
    var p: vec3f; // x and y across the map, -1 to 1 for all of a face or a cone; z: metres away from the lamp, along its axis
    if shape.z > 0.0 {
        // Six faces that look along the axes of the world, the one that the place is in. A slanted surface comes nearer within
        // the filter's reach; out along its normal it clears that, as under the sun.
        let away = abs(off);
        let z = max(away.x, max(away.y, away.z));
        let along = select(select(n.z, n.y, away.y >= away.z), n.x, away.x >= away.y && away.x >= away.z);
        let v = off + n * (2.0 * z / (LAMP_ROOM * tile) * (soft.reach + 0.5) * sqrt(saturate(1.0 - along * along)));
        let a = abs(v);
        var face = 0u;
        if a.x >= a.y && a.x >= a.z {
            face = select(0u, 1u, v.x < 0.0);
            p = vec3f(select(v.z, -v.z, v.x < 0.0), v.y, a.x);
        } else if a.y >= a.z {
            face = select(2u, 3u, v.y < 0.0);
            p = vec3f(select(v.x, -v.x, v.y < 0.0), v.z, a.y);
        } else {
            face = select(4u, 5u, v.z < 0.0);
            p = vec3f(select(-v.x, v.x, v.z < 0.0), v.y, a.z);
        }
        corner += vec2f(f32(face % 3u), f32(face / 3u)) * tile;
    } else {
        // One map of twice the size along the cone.
        side = 2.0 * tile;
        let d = frame.lamps[i].toward;
        let wide = sqrt(1.0 - d.w * d.w) / d.w; // the tangent of half the cone
        let along = dot(n, d.xyz);
        let v = off + n * (2.0 * max(dot(off, d.xyz), 0.0) * wide / (LAMP_ROOM * side) * (soft.reach + 0.5) * sqrt(saturate(1.0 - along * along)));
        let turn = select(-1.0, 1.0, d.z >= 0.0);
        let k = -1.0 / (turn + d.z);
        let right = vec3f(1.0 + turn * d.x * d.x * k, turn * d.x * d.y * k, -turn * d.x);
        let up = vec3f(d.x * d.y * k, turn + d.y * d.y * k, -d.y);
        p = vec3f(-dot(v, right) / wide, dot(v, up) / wide, dot(v, d.xyz));
    }
    if p.z <= LAMP_NEAR {
        return 1.0;
    }
    let at = corner + (vec2f(p.x, -p.y) / p.z * (0.5 * LAMP_ROOM) + 0.5) * side - 0.5;
    if any(at < corner - 0.5) || any(at > corner + side - 0.5) {
        return 1.0;
    }
    return mix(1.0, filtered(lamp_map, lamp_cmp, at, corner, side, 1.0 / size, soft, 1.0 - LAMP_NEAR / (p.z * LAMP_NEARER)), shape.w);
}

// How much light of a lamp a matte surface shows, by its angle.
fn lamp_matte(ray: LampRay, n: vec3f) -> f32 {
    let ndl = dot(n, ray.to);
    return ray.amount * mix(saturate(ndl), smoothstep(-0.05, 0.3, ndl), LAMP_CEL);
}

// The light of all lamps on a matte surface, for lighting to multiply with its color. The lamps with a shadow come first in the
// list and have a loop of their own: the filter in the loop of the others would make every frame slower that has no shadow.
fn lamp_light(world: vec3f, n: vec3f) -> vec3f {
    var sum = vec3f(0.0);
    for (var i = frame.lamp_count.y; i < frame.lamp_count.x; i++) {
        let ray = lamp_ray(i, world);
        if ray.amount > 0.0 {
            sum += frame.lamps[i].color.rgb * lamp_matte(ray, n);
        }
    }
    for (var i = 0u; i < frame.lamp_count.y; i++) {
        let ray = lamp_ray(i, world);
        if ray.amount > 0.0 {
            let much = lamp_matte(ray, n);
            if much > 0.0 {
                sum += frame.lamps[i].color.rgb * (much * lamp_visible(i, world, n));
            }
        }
    }
    return sum;
}

fn lamp_gleam(i: u32, ray: LampRay, n: vec3f, v: vec3f, tight: f32) -> f32 {
    let strength = ray.amount * frame.lamps[i].shape.y;
    if strength <= 0.0 {
        return 0.0;
    }
    let half = ray.to + v;
    let blinn = pow(saturate(dot(n, half * inverseSqrt(max(dot(half, half), 1e-8)))), tight);
    return strength * smoothstep(0.45, 0.55, blinn) * smoothstep(0.0, 0.1, dot(n, ray.to));
}

// The highlights of all lamps on a glossy surface, to add as they are. v: toward the eye; tight: the power of the highlight,
// about 10 for a wide one and 80 for a small one. Each lamp gleams as strongly as its `shape.y` says. It has loops of its own:
// call it only for what shines.
fn lamp_shine(world: vec3f, n: vec3f, v: vec3f, tight: f32) -> vec3f {
    var sum = vec3f(0.0);
    for (var i = frame.lamp_count.y; i < frame.lamp_count.x; i++) {
        sum += frame.lamps[i].color.rgb * lamp_gleam(i, lamp_ray(i, world), n, v, tight);
    }
    for (var i = 0u; i < frame.lamp_count.y; i++) {
        let much = lamp_gleam(i, lamp_ray(i, world), n, v, tight);
        if much > 0.0 {
            sum += frame.lamps[i].color.rgb * (much * lamp_visible(i, world, n));
        }
    }
    return sum;
}
