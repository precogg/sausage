// The lamps of platform.PointLight, for lighting.part.saus.wgsl.
#include "frame"

const LAMP_CEL: f32 = 0.5;       // as CEL of the sun, but softer: what is near a lamp is lit from many sides of it
const LAMP_SIZE_SQ: f32 = 0.04;  // a lamp is a ball of 20 cm, so that nothing at it is endlessly bright

// What arrives at a place from one lamp, and from where. `amount` is 1 a metre before a lamp of energy 1.
struct LampRay {
    to: vec3f,
    amount: f32,
}

// It falls with the square of the distance, and is eased down to nothing at the radius.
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
    let toward = frame.lamps[i].toward;
    if toward.w > -1.5 {
        let cone = saturate((dot(-to, toward.xyz) - toward.w) / (frame.lamps[i].color.w - toward.w));
        amount *= cone * cone * (3.0 - 2.0 * cone);
    }
    return LampRay(to, amount);
}

// The light of all lamps on a matte surface, for lighting to multiply with its color.
fn lamp_light(world: vec3f, n: vec3f) -> vec3f {
    var sum = vec3f(0.0);
    for (var i = 0u; i < frame.lamp_count.x; i++) {
        let ray = lamp_ray(i, world);
        if ray.amount > 0.0 {
            let ndl = dot(n, ray.to);
            sum += frame.lamps[i].color.rgb * (ray.amount * mix(saturate(ndl), smoothstep(-0.05, 0.3, ndl), LAMP_CEL));
        }
    }
    return sum;
}

// The highlights of all lamps on a glossy surface, to add as they are. v: toward the eye; tight: the power of the highlight,
// about 10 for a wide one and 80 for a small one. It is a loop of its own: call it only for what shines.
fn lamp_shine(world: vec3f, n: vec3f, v: vec3f, tight: f32) -> vec3f {
    var sum = vec3f(0.0);
    for (var i = 0u; i < frame.lamp_count.x; i++) {
        let ray = lamp_ray(i, world);
        if ray.amount > 0.0 {
            let half = ray.to + v;
            let blinn = pow(saturate(dot(n, half * inverseSqrt(max(dot(half, half), 1e-8)))), tight);
            sum += frame.lamps[i].color.rgb * (ray.amount * smoothstep(0.45, 0.55, blinn) * smoothstep(0.0, 0.1, dot(n, ray.to)));
        }
    }
    return sum;
}
