// The ground, with its lines, sharp from any distance. param_0 is the arena (0 meadow, 1 neon, 2 frost), param_1 the time in
// seconds, param_2 how long ago someone scored (below 0: nobody), and param_3 where on x that was.
#include "surface"

#include "pitch"

fn hash(p: vec2f) -> f32 {
    return fract(sin(dot(p, vec2f(127.1, 311.7))) * 43758.5453);
}
fn noise(p: vec2f) -> f32 {
    let i = floor(p);
    let f = p - i;
    let u = f * f * (3.0 - 2.0 * f);
    return mix(mix(hash(i), hash(i + vec2f(1.0, 0.0)), u.x), mix(hash(i + vec2f(0.0, 1.0)), hash(i + vec2f(1.0, 1.0)), u.x), u.y);
}

// The groundskeeper's stencil. Positive y is up on the badge.
fn ink(distance_to_edge: f32, px: f32) -> f32 {
    return 1.0 - smoothstep(-0.5 * px, 0.5 * px, distance_to_edge);
}

fn badge(p: vec2f, px: f32, green: vec3f, coverage: f32) -> vec3f {
    let r = length(p);
    let x = abs(p.x);
    let y = -p.y;
    let chalk = vec3f(0.57, 0.62, 0.38);
    let ochre = vec3f(0.55, 0.32, 0.054);
    let base = green * vec3f(0.48, 0.57, 0.90);
    var paint = mix(base, chalk, ink(abs(r - 3.14) - 0.036, px));

    // Three swept feathers and their mirror. One common cut around the ball.
    let sweep = y - 0.19 * (x - 1.0) * (x - 1.0);
    let reach = x - sweep * 0.64;
    let top = max(abs(sweep - 0.56) - 0.19, reach - 2.30);
    let mid = max(abs(sweep - 0.04) - 0.18, reach - 2.25);
    let low = max(abs(sweep + 0.46) - 0.16, reach - 2.20);
    let wing = max(1.22 - r, max(0.80 - x, min(top, min(mid, low))));
    paint = mix(paint, chalk, ink(wing, px));

    // Brass sunbursts above the ball, three crests of surf below.
    let angle = atan2(x, max(0.01, y));
    let spoke = abs(fract(angle * (12.0 / 3.14159) + 0.5) - 0.5);
    let ray = max((spoke - 0.19) * r * 0.26, max(1.36 - r, r - 2.64 + angle * 1.35));
    paint = mix(paint, ochre, ink(max(ray, angle - 0.87), px));
    let wave = y - 0.10 * cos(5.5 * x);
    let sea = min(max(abs(wave + 1.39) - 0.098, x - 1.73),
              min(max(abs(wave + 1.83) - 0.090, x - 1.45),
                  max(abs(wave + 2.27) - 0.078, x - 0.91)));
    paint = mix(paint, chalk, ink(sea, px));

    // Curved panel seams keep the sun distinct from the live white ball.
    let seam = min(abs(x - 0.40 - 0.36 * y * y), abs(y - 0.23 + 0.45 * x * x));
    let ball = min(max(r - 0.81, 0.060 - seam), abs(r - 1.01) - 0.064);
    paint = mix(paint, ochre, ink(ball, px));
    return mix(green, paint, coverage * ink(r - 3.43, px));
}

// The monorail's striped sunset and inclined orbit. Keep its luminance
// below the live ball, even at the top of the beat.
fn orbit(p: vec2f, px: f32) -> vec3f {
    let q = vec2f(dot(p, vec2f(0.94,-0.342)), dot(p, vec2f(0.342,0.94)));
    let d = length(p);
    let rim = abs(length(q * vec2f(1.0, 3.2)) - 2.87);
    let disc = ink(d - 1.82, px);
    let scan = abs(fract((p.y + 0.1) * 3.3) - 0.5);
    let stripe = ink((scan - 0.39 + 0.15*p.y) * 0.30, px);
    let gradient = mix(vec3f(0.85,0.28,0.043), vec3f(0.51,0.012,0.32), saturate(0.5 + p.y * 0.32));
    let planet = gradient * disc * max(stripe, ink(p.y + 0.24, px));
    let mask = max(ink(-q.y, px), ink(1.97 - d, px));
    let ring = ink(rim - 0.115, px*2.0) * mask;
    let horizon = ink(abs(d - 3.19) - 0.028, px);
    let star = abs(p - vec2f(-1.85,-1.6));
    let flare = ink(sqrt(star.x) + sqrt(star.y) - 0.67, px*2.0);
    return planet * (1.0 - ink(rim - 0.32,px)*mask) * 0.63
        + vec3f(0.05,0.53,0.73) * (ring + horizon*0.5 + flare);
}

// Six branches with a negative-space diamond through the centre.
fn crystal(p: vec2f, px: f32, ice: vec3f) -> vec3f {
    let r = length(p);
    let q = abs(p);
    let a = abs(fract(atan2(q.x, max(0.0001,q.y)) * 0.95493 + 0.5) - 0.5) * 1.0472;
    let x = r*sin(a);
    let y = r*cos(a);
    let stem = max(x - 0.097, y - 2.78);
    let arms = min(max(abs(y - x - 1.16) - 0.115, x - 0.63),
                   max(abs(y - x - 1.87) - 0.11, x - 0.44));
    let branch = max(min(stem, arms), 0.62 - y);
    let hub = abs(y + x*0.57735 - 0.78) - 0.086;
    let mark = ink(min(min(hub,branch), abs(r - 3.14) - 0.042), px);
    let blue = mix(vec3f(0.024,0.115,0.235),vec3f(0.07,0.32,0.47),q.x * 0.3);
    let crest = mix(blue, vec3f(0.81,0.95,1.0), mark);
    return mix(ice,crest,ink(r - 3.41,px) * 0.89);
}

@fragment fn main(s: Surface) -> @location(0) vec4f {
    let p = s.world.xz;
    let px = max(length(vec2f(length(dpdx(p)), length(dpdy(p)))), 0.001);
    let stripe = smoothstep(-0.02, 0.02, sin(p.x * 3.14159 / 1.9));
    let fine = mix(noise(p * 14.0), 0.5, saturate(px * 12.0));
    let broad = noise(p * 0.6);
    var line = ink(field_lines(p) - 0.058, px);
    var ground: vec3f;
    var paint_color = vec3f(0.88, 0.95, 0.88);
    var glow = vec3f(0.0);
    var shine = 0.0;
    if s.param.x < 0.5 {
        let q = abs(p);
        let edge = verge(p);
        let margin = smoothstep(-0.67, -0.59, edge);
        let box = meadow_box(p);
        let pen = ink(max(-box.x, box.y), px);
        let dry = noise(p * 1.83) - 0.5;
        let fleck = noise(vec2f(p.x * 8.0, p.y * 3.0));
        let coverage = 0.81 + 0.20 * dry + 0.18 * (fleck - 0.5);
        ground = meadow_green(meadow_stripe(p)) * (0.66 + 0.31 * fine + 0.32 * broad + 0.14 * dry);
        ground += vec3f(0.022, 0.020, 0.002) * fleck;
        ground *= mix(vec3f(1.0), vec3f(0.48, 0.68, 0.91), max(margin, pen * 0.72));
        if length(p) < 3.5 {
            ground = badge(p, px, ground, coverage);
        }
        // Team bunting between the two chalk lines, strongest by the goals.
        let ribbon = ink(max(abs(edge + 0.28) - 0.27, -box.y), px);
        let team = select(vec3f(0.08, 0.24, 0.54), vec3f(0.63, 0.19, 0.045), p.x > 0.0);
        let chevron = abs(fract((q.x - q.y - abs(edge + 0.28)) / 1.25) - 0.5);
        let faded = 0.28 + 0.25 * smoothstep(0.24, 0.31, chevron);
        ground = mix(ground, team, ribbon * faded * coverage * smoothstep(2.0, 15.0, q.x));
        let pinstripe = max(abs(edge + 0.56) - 0.036, -box.y);
        let chalk = field_lines(p) - 0.066 + 0.03 * (fleck - 0.5);
        line = max(ink(chalk, px), 0.59 * ink(pinstripe, px)) * coverage;
        paint_color = vec3f(0.88, 0.88, 0.63);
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
        let centre = ink(length(p) - 3.43, px);
        glow = mix(glow, orbit(p,px), centre);
        ground *= 1.0 - centre * 0.67;
        let lane = ink(abs(verge(p) + 0.24) - 0.027,px);
        glow += vec3f(0.38,0.035,0.25) * lane;
        shine = 0.6;
    } else {
        let scratch = smoothstep(0.80, 0.97, noise(vec2f(p.x * 0.7 + p.y * 0.3, p.y * 9.0 - p.x * 4.0)));
        ground = mix(vec3f(0.25, 0.46, 0.61), vec3f(0.42, 0.63, 0.78), stripe * 0.6 + broad * 0.4) + scratch * 0.14;
        let rink = abs(p) - vec2f(8.0,4.5);
        let circle = length(rink);
        let spot = min(circle - 0.18, abs(circle - 1.65) - 0.044);
        let tick = max(abs(abs(rink.x)-1.66)-0.17, abs(abs(rink.y)-0.33)-0.044);
        let cut = abs(length(p-vec2f(2.8,6.0))-9.1+noise(p*1.2)*0.08);
        ground += vec3f(0.095) * ink(cut-0.025,px);
        ground *= 1.0 - smoothstep(-0.34,0.08,verge(p))*0.29;
        ground = mix(ground,vec3f(0.42,0.045,0.063),ink(min(tick,spot),px)*0.67);
        ground = crystal(p,px,ground);
        paint_color = vec3f(0.56, 0.045, 0.095);
        if abs(p.x) > 1.0 { paint_color = vec3f(0.025, 0.135, 0.38); }
        shine = 0.9;
    }
    // A wave runs over the ground from the goal.
    glow += goal_wave(p, s.param.z, s.param.w);
    let own = mix(ground, paint_color, line * 0.9);
    return vec4f(light(s, own, shine) + glow + own * line * select(0.0, 0.9, s.param.x > 0.5 && s.param.x < 1.5), 1.0);
}
