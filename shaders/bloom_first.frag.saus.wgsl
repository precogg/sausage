// What glows, at half the size. Five overlapping squares of four taps each; the brighter a square, the less it weighs, so that
// one white pixel that comes and goes does not flicker (Jimenez 2014, Karis 2013).
#include "lens"

@each_view @slot(0) var scene: texture_2d<f32>;
@slot(0) var scene_smp: sampler;

// lens.a: x: from here on it glows; y: half the width of the border; z: how much of it all is kept; w: exposure

fn bright(p: vec2f) -> vec3f {
    let c = safe(textureSampleLevel(scene, scene_smp, inside(p, lens.from_) / vec2f(textureDimensions(scene)), 0.0).rgb);
    let top = max(c.r, max(c.g, c.b));
    let soft = clamp(top - lens.a.x + lens.a.y, 0.0, 2.0 * lens.a.y);
    let kept = max(top - lens.a.x, soft * soft / (4.0 * lens.a.y + 1e-5));
    return c * clamp(kept / max(top, 1e-5), 0.0, 1.0);
}

fn square(a: vec3f, b: vec3f, c: vec3f, d: vec3f, share: f32) -> vec4f {
    let mean = (a + b + c + d) * 0.25;
    let w = share / (1.0 + luma(mean) * lens.a.w);
    return vec4f(mean * w, w);
}

#include "screen_in"

@fragment fn main(screen: ScreenIn) -> @location(0) vec4f {
    let at = screen.at;
    let p = lens.from_.xy + in_pane(at) * lens.from_.zw;
    let s = lens.from_.zw / lens.to.zw * 0.5;
    let mid = bright(p);
    let n = bright(p + s * vec2f(0.0, -2.0));
    let e = bright(p + s * vec2f(2.0, 0.0));
    let u = bright(p + s * vec2f(0.0, 2.0));
    let w = bright(p + s * vec2f(-2.0, 0.0));
    let sum = square(bright(p + s * vec2f(-1.0, -1.0)), bright(p + s * vec2f(1.0, -1.0)), bright(p + s * vec2f(-1.0, 1.0)), bright(p + s), 0.5)
        + square(bright(p + s * vec2f(-2.0, -2.0)), n, w, mid, 0.125)
        + square(n, bright(p + s * vec2f(2.0, -2.0)), mid, e, 0.125)
        + square(w, mid, bright(p + s * vec2f(-2.0, 2.0)), u, 0.125)
        + square(mid, e, u, bright(p + s * vec2f(2.0, 2.0)), 0.125);
    return vec4f(sum.rgb / sum.a * lens.a.z, 1.0);
}
