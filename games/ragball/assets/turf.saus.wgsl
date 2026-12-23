// The ground, with its lines, sharp from any distance. param_0 is the arena (0 meadow, 1 neon, 2 frost), param_1 the time in
// seconds, param_2 how long ago someone scored (below 0: nobody), and param_3 where on x that was.
#include "surface"

const HALF: vec2f = vec2f(19.0, 11.0);
const GOAL: f32 = 3.4;

fn hash(p: vec2f) -> f32 {
    return fract(sin(dot(p, vec2f(127.1, 311.7))) * 43758.5453);
}
fn noise(p: vec2f) -> f32 {
    let i = floor(p);
    let f = p - i;
    let u = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash(i), hash(i + vec2f(1.0, 0.0)), u.x), mix(hash(i + vec2f(0.0, 1.0)), hash(i + vec2f(1.0, 1.0)), u.x), u.y);
}
// Metres to the nearest line of the pitch.
fn lines(p: vec2f) -> f32 {
    let q = abs(p);
    var d = abs(p.x);
    d = min(d, abs(length(p) - 3.5));
    d = min(d, abs(q.x - (HALF.x - 0.05)));
    d = min(d, max(length(p) - 0.12, 0.0));
    let box = vec2f(HALF.x - 5.0, GOAL + 1.5);
    if q.y < box.y { d = min(d, abs(q.x - box.x)); }
    if q.x > box.x { d = min(d, abs(q.y - box.y)); }
    let arc = length(vec2f(q.x - (HALF.x - 5.0), q.y)) - 2.0;
    if q.x < box.x { d = min(d, abs(arc)); }
    return d;
}

@fragment fn main(s: Surface) -> @location(0) vec4f {
    let p = s.world.xz;
    let px = max(length(vec2f(length(dpdx(p)), length(dpdy(p)))), 0.001);
    let stripe = smoothstep(-0.02, 0.02, sin(p.x * 3.14159 / 1.9));
    let fine = mix(noise(p * 14.0), 0.5, saturate(px * 12.0));
    let broad = noise(p * 0.6);
    let line = 1.0 - smoothstep(0.055, 0.055 + px, lines(p));
    var ground: vec3f;
    var paint_color = vec3f(0.88, 0.95, 0.88);
    var glow = vec3f(0.0);
    var shine = 0.0;
    if s.param.x < 0.5 {
        ground = mix(vec3f(0.050, 0.185, 0.045), vec3f(0.070, 0.245, 0.060), stripe) * (0.78 + 0.34 * fine + 0.2 * broad);
    } else if s.param.x < 1.5 {
        // A dance floor that beats in time.
        let cell = abs(fract(p / 1.9) - 0.5);
        let grid = smoothstep(0.47, 0.495, max(cell.x, cell.y));
        let tile = hash(floor(p / 1.9));
        let beat = pow(1.0 - fract(s.param.y * 2.1), 3.0);
        ground = mix(vec3f(0.020, 0.014, 0.055), vec3f(0.032, 0.020, 0.085), tile);
        glow = grid * mix(vec3f(0.06, 0.45, 0.60), vec3f(0.60, 0.05, 0.45), saturate(p.x / 38.0 + 0.5)) * (0.35 + 0.65 * beat);
        glow += vec3f(0.10, 0.03, 0.16) * step(0.86, fract(tile * 7.0 + floor(s.param.y * 2.1) * 0.37)) * beat;
        paint_color = vec3f(0.25, 1.0, 1.0);
        shine = 0.6;
    } else {
        let scratch = smoothstep(0.80, 0.97, noise(vec2f(p.x * 0.7 + p.y * 0.3, p.y * 9.0 - p.x * 4.0)));
        ground = mix(vec3f(0.42, 0.62, 0.78), vec3f(0.52, 0.71, 0.84), stripe * 0.6 + broad * 0.4) + scratch * 0.14;
        paint_color = vec3f(0.85, 0.12, 0.16);
        if abs(p.x) > 1.0 { paint_color = vec3f(0.10, 0.28, 0.72); }
        shine = 0.9;
    }
    // A wave runs over the ground from the goal.
    if s.param.z >= 0.0 && s.param.z < 2.0 {
        let far = length(p - vec2f(s.param.w, 0.0));
        let at = far - s.param.z * 24.0;
        glow += vec3f(1.0, 0.72, 0.30) * exp(-at * at * 0.35) * (1.0 - s.param.z * 0.5) * 0.8;
    }
    let own = mix(ground, paint_color, line * 0.9);
    return vec4f(light(s, own, shine) + glow + own * line * select(0.0, 0.9, s.param.x > 0.5 && s.param.x < 1.5), 1.0);
}
