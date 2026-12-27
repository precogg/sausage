// Ink on edges and folds, blended with alpha. It looks along both axes of the picture for two things:
//
// A gap, where a thing ends before another. The line lies on the farther one, where the hull of an outlined mesh covers it.
// Its depth is between the two, so that of a pixel with several samples it takes those of the farther one alone.
// A fold, where two flat faces meet. The line lies on both.
//
// Of a flat face the depth is a straight line through the picture, however far away and from whatever side it is seen. So
// what is flat gives exactly nothing.
#include "pane"

const REACH: i32 = 10;             // for the widest line of 8 px
const TAPS: u32 = 21u;             // 2 * REACH + 1
const STAIR: i32 = 12;             // how far along an edge its next steps are looked for
const NOISE: f32 = 1.5e-7;         // what a depth may be off by
const FOLD_COS: vec2f = vec2f(0.766, 0.906); // no line where faces meet at less than 25 degrees, and all of it from 40 on

// The first and the last pixel of the pane.
fn low() -> vec2i { return max(vec2i(ceil(frame.viewport.zw - 0.5)), vec2i(0)); }
fn high() -> vec2i {
    return min(vec2i(ceil(frame.viewport.zw + frame.viewport.xy - 0.5)), vec2i(textureDimensions(depth_map))) - 1;
}

// One over the metres ahead, times what near and far make of it. 0 in the sky.
fn inverse_at(px: vec2i) -> f32 {
    let depth = depth_at(px);
    return select(depth + frame.eye.w / (frame.ahead.w - frame.eye.w), 0.0, depth <= 0.0);
}

// Beyond the border of the pane a face goes on as it was before it.
fn tap(px: vec2i, lo: vec2i, hi: vec2i) -> f32 {
    let c = clamp(px, lo, hi);
    let here = inverse_at(c);
    if all(c == px) {
        return here;
    }
    return 2.0 * here - inverse_at(clamp(2 * c - px, lo, hi));
}

fn metres(inverse: f32) -> f32 {
    return frame.eye.w * frame.ahead.w / (max(inverse, 1e-12) * (frame.ahead.w - frame.eye.w));
}

// How far the edge between two pixels is from the middle between them, toward the nearer thing. Depth has one sample per
// pixel and so an edge is a stair: the line goes through the middles of its steps.
fn stair_offset(far_px: vec2i, to_near: vec2i, between: f32, lo: vec2i, hi: vec2i) -> f32 {
    let along = abs(to_near.yx);
    var runs = vec2f(0.0);
    var ends = vec2f(0.0);
    for (var side = 0; side < 2; side++) {
        let step = along * (2 * side - 1);
        var run = STAIR;
        for (var i = 1; i <= STAIR; i++) {
            let at = far_px + step * i;
            if any(at < lo) || any(at > hi) {
                break;
            }
            let near_is = tap(at + to_near, lo, hi) > between;
            let far_is = tap(at, lo, hi) <= between;
            if !(near_is && far_is) {
                // The nearer thing ends: the edge goes toward it. It comes closer: away from it.
                ends[side] = select(-0.5, 0.5, !near_is);
                run = i - 1;
                break;
            }
        }
        runs[side] = f32(run) + 0.5;
    }
    // From half a step at one end to half a step at the other; where both go the same way, to none in the middle.
    let at = runs.x / (runs.x + runs.y);
    if ends.x * ends.y > 0.0 {
        return ends.x * abs(2.0 * at - 1.0);
    }
    return mix(ends.x, ends.y, at);
}

struct Mark {
    cover: f32,
    metres: f32,
    over: f32, // it covers what is farther than this, as inverse_at has it
}

// One over the metres of the pixels on an axis, with the pixel itself in the middle.
var<private> taps: array<f32, TAPS>;
fn t(i: i32) -> f32 { return taps[i + REACH]; }

// Lines of gaps along one axis.
fn gap_mark(px: vec2i, axis: vec2i, reach: i32, lo: vec2i, hi: vec2i) -> Mark {
    let width = frame.crease.y;
    var best = Mark(0.0, 1.0, 0.0);
    for (var side = -1; side <= 1; side += 2) {
        for (var i = -1; i < reach; i++) {
            let far = t(side * i);
            let near = t(side * (i + 1));
            if near <= far || far <= 0.0 {
                continue;
            }
            // On a face the step between two pixels is as large as its neighbours, and at a fold it is between them.
            let more = near - far - max(abs(far - t(side * (i - 1))), abs(t(side * (i + 2)) - near));
            if more <= NOISE * 4.0 {
                continue;
            }
            let near_m = metres(near);
            let gap = metres(near - more) - near_m;
            let least = 0.04 + 0.002 * near_m;
            let seen = smoothstep(least, least * 4.0, gap);
            if seen > 0.0 {
                let off = stair_offset(px + axis * side * i, axis * side, 0.5 * (near + far), lo, hi);
                let away = f32(i) + 0.5 + off;
                let cover = seen * saturate(width + 0.5 - away);
                if cover > best.cover {
                    best = Mark(cover, near_m, 0.5 * (near + far));
                }
            }
        }
    }
    return best;
}

// The line of a fold that crosses one axis near the pixel.
// `m` is how far from the pixel the faces are looked at.
fn fold_mark(px: vec2i, axis: vec2i, m: i32, lo: vec2i, hi: vec2i) -> Mark {
    let none = Mark(0.0, 1.0, 0.0);
    let width = frame.crease.y;
    let here = t(0);
    let a = vec3f(t(-m), t(-m - 1), t(-m - 2));
    let b = vec3f(t(m), t(m + 1), t(m + 2));
    if min(min(min(a.x, a.y), a.z), min(min(b.x, b.y), b.z)) <= 0.0 {
        return none;
    }
    // Both faces go on to the pixel; `apart` is how far they are from each other there.
    let slope_a = a.x - a.y;
    let slope_b = b.y - b.x;
    let kink = slope_b - slope_a;
    let bent = max(abs(a.x - 2.0 * a.y + a.z), abs(b.x - 2.0 * b.y + b.z));
    // What is round bends everywhere, a third as much as over the whole.
    let sharp = (1.0 - smoothstep(0.12, 0.28, bent / max(abs(kink), 1e-12))) * saturate(abs(kink) / (NOISE * 6.0) - 1.0);
    let apart = (a.x + slope_a * f32(m)) - (b.x - slope_b * f32(m));
    if sharp <= 0.0 || abs(apart) > abs(kink) * f32(m) {
        return none;
    }
    // The same faces along the other axis.
    let other = axis.yx;
    let pa = px - axis * (m + 1);
    let pb = px + axis * (m + 1);
    let cross_a = 0.5 * (tap(pa + other, lo, hi) - tap(pa - other, lo, hi));
    let cross_b = 0.5 * (tap(pb + other, lo, hi) - tap(pb - other, lo, hi));
    let away = abs(apart) / max(length(vec2f(kink, cross_b - cross_a)), 1e-12);
    let cover = saturate(min(width * 0.5, away + 0.5) - max(-width * 0.5, away - 0.5));
    // A face is where x, y and depth over metres add up to one, so these are its normal.
    let pixel = 2.0 * length(frame.up.xyz) / frame.viewport.y;
    let ray = (vec2f(px) + 0.5 - frame.viewport.zw - 0.5 * frame.viewport.xy) * pixel;
    let ga = select(vec2f(cross_a, slope_a), vec2f(slope_a, cross_a), axis.x == 1) / pixel;
    let gb = select(vec2f(cross_b, slope_b), vec2f(slope_b, cross_b), axis.x == 1) / pixel;
    let na = normalize(vec3f(ga, a.x + slope_a * f32(m) - dot(ga, ray)));
    let nb = normalize(vec3f(gb, b.x - slope_b * f32(m) - dot(gb, ray)));
    return Mark(cover * sharp * (1.0 - smoothstep(FOLD_COS.x, FOLD_COS.y, dot(na, nb))), metres(here), here * 1.05);
}

// The largest bend along an axis. Most of a picture is flat and ends here.
fn uneven(px: vec2i, axis: vec2i, reach: i32, lo: vec2i, hi: vec2i) -> f32 {
    let first = px - axis * (reach + 1);
    let last = px + axis * (reach + 1);
    let whole = all(first >= lo) && all(last <= hi);
    var most = 0.0;
    var before = 0.0;
    var slope = 0.0;
    for (var i = 0; i <= 2 * reach + 2; i++) {
        let at = first + axis * i;
        var now: f32;
        if whole { now = inverse_at(at); } else { now = tap(at, lo, hi); }
        let next = now - before;
        if i > 1 {
            most = max(most, abs(next - slope));
        }
        slope = next;
        before = now;
    }
    return most;
}

struct Out {
    @location(0) color: vec4f,
    @builtin(frag_depth) depth: f32,
}

#include "screen_in"

@fragment fn main(screen: ScreenIn) -> Out {
    let at = screen.at;
    let px = vec2i(at.xy);
    let lo = low();
    let hi = high();
    let here = inverse_at(px);
    if here <= 0.0 {
        discard;
    }
    let reach = min(i32(ceil(frame.crease.y + 0.5)), REACH - 1);
    // A tenth of what the smallest fold makes.
    let least = max(NOISE * 4.0, here * 0.2 * length(frame.up.xyz) / frame.viewport.y);
    var best = Mark(0.0, 1.0, 0.0);
    for (var k = 0; k < 2; k++) {
        let axis = vec2i(1 - k, k);
        if uneven(px, axis, reach, lo, hi) > least {
            for (var i = -reach - 1; i <= reach + 1; i++) {
                taps[i + REACH] = tap(px + axis * i, lo, hi);
            }
            let gap = gap_mark(px, axis, reach, lo, hi);
            if gap.cover > best.cover {
                best = gap;
            }
            // Near by for narrow faces, and farther off for wide lines.
            for (var m = 1; m <= max(1, i32(ceil(0.5 * frame.crease.y))); m++) {
                let fold = fold_mark(px, axis, m, lo, hi);
                if fold.cover > best.cover {
                    best = fold;
                }
            }
        }
    }
    // Light adds up in linear terms, and the eye does not: a line over two half covered pixels has to look as dark as one
    // over a whole one.
    let ink = (1.0 - pow(1.0 - best.cover, 2.2)) * frame.crease.x * (1.0 - smoothstep(0.7 * frame.crease.z, frame.crease.z, best.metres));
    if ink <= 0.002 {
        discard;
    }
    return Out(vec4f(0.0, 0.0, 0.0, ink), saturate(best.over - frame.eye.w / (frame.ahead.w - frame.eye.w)));
}
