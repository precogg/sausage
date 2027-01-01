// FXAA 3.11 by Timothy Lottes, its "quality" kind with preset 29. It finds the edges a pixel lies on by luma, walks along to
// both ends, and shifts the pixel over by as much as the edge covers it.
#include "post"

@slot(0) var<uniform> stage: Stage;
@each_view @slot(0) var image: texture_2d<f32>;
@slot(0) var smp: sampler;

const SUBPIX: f32 = 0.75;
const EDGE: f32 = 0.125;
const EDGE_MIN: f32 = 0.0312;

fn at_px(p: vec2f) -> vec4f {
    return textureSampleLevel(image, smp, clamp(p, stage.area.xy, stage.area.zw) / vec2f(textureDimensions(image)), 0.0);
}

fn luma_at(p: vec2f) -> f32 {
    let c = at_px(p);
    return select(c.a, luma_of(c.rgb), stage.step.w > 0.0);
}

fn step_of(i: i32) -> f32 {
    if i < 5 { return 1.0; }
    if i == 5 { return 1.5; }
    if i < 10 { return 2.0; }
    return select(8.0, 4.0, i == 10);
}

fn smoothed(p: vec2f) -> vec4f {
    let here = at_px(p);
    let m = select(here.a, luma_of(here.rgb), stage.step.w > 0.0);
    var n = luma_at(p + vec2f(0.0, -1.0));
    var s = luma_at(p + vec2f(0.0, 1.0));
    let e = luma_at(p + vec2f(1.0, 0.0));
    let w = luma_at(p + vec2f(-1.0, 0.0));
    let most = max(m, max(max(n, s), max(e, w)));
    let range = most - min(m, min(min(n, s), min(e, w)));
    if range < max(EDGE_MIN, most * EDGE) {
        return here;
    }
    let nw = luma_at(p + vec2f(-1.0, -1.0));
    let ne = luma_at(p + vec2f(1.0, -1.0));
    let sw = luma_at(p + vec2f(-1.0, 1.0));
    let se = luma_at(p + vec2f(1.0, 1.0));
    let across = abs(nw + sw - 2.0 * w) + 2.0 * abs(n + s - 2.0 * m) + abs(ne + se - 2.0 * e);
    let upright = abs(sw + se - 2.0 * s) + 2.0 * abs(w + e - 2.0 * m) + abs(nw + ne - 2.0 * n);
    let level = across >= upright;
    let mean = (2.0 * (n + s + e + w) + nw + ne + sw + se) / 12.0;
    if !level {
        n = w;
        s = e;
    }
    let to_n = abs(n - m) >= abs(s - m);
    let gradient = max(abs(n - m), abs(s - m)) * 0.25;
    let side = select(1.0, -1.0, to_n);
    let half_way = select(s + m, n + m, to_n) * 0.5;
    let toward = select(vec2f(side, 0.0), vec2f(0.0, side), level);
    let along = select(vec2f(0.0, 1.0), vec2f(1.0, 0.0), level);
    let on_edge = p + toward * 0.5;

    var far_n = 1.0;
    var far_p = 1.0;
    var end_n = luma_at(on_edge - along) - half_way;
    var end_p = luma_at(on_edge + along) - half_way;
    for (var i = 1; i < 12; i++) {
        let more_n = abs(end_n) < gradient;
        let more_p = abs(end_p) < gradient;
        if !more_n && !more_p {
            break;
        }
        if more_n {
            far_n += step_of(i);
            end_n = luma_at(on_edge - along * far_n) - half_way;
        }
        if more_p {
            far_p += step_of(i);
            end_p = luma_at(on_edge + along * far_p) - half_way;
        }
    }
    let below = m - half_way < 0.0;
    let good = select((end_p < 0.0) != below, (end_n < 0.0) != below, far_n < far_p);
    let by_edge = select(0.0, 0.5 - min(far_n, far_p) / (far_n + far_p), good);
    let c = saturate(abs(mean - m) / range);
    let shaped = (3.0 - 2.0 * c) * c * c;
    return at_px(p + toward * max(by_edge, shaped * shaped * SUBPIX));
}

#include "screen_in"

@fragment fn main(screen: ScreenIn) -> @location(0) vec4f {
    let at = screen.at;
    let c = smoothed(at.xy);
    return finished(stage, c.rgb, at.xy, c.a);
}
