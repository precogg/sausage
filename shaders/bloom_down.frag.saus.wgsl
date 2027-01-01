// The next smaller copy, with thirteen taps, so that what moves by a pixel does not jump (Jimenez 2014).
#include "lens"

@each_view @slot(0) var larger: texture_2d<f32>;
@slot(0) var larger_smp: sampler;

// lens.a: xy: from one tap to the next, in texels of the larger one

fn tap(p: vec2f) -> vec3f { return textureSampleLevel(larger, larger_smp, inside(p, lens.from_) / vec2f(textureDimensions(larger)), 0.0).rgb; }

#include "screen_in"

@fragment fn main(screen: ScreenIn) -> @location(0) vec4f {
    let at = screen.at;
    let p = lens.from_.xy + in_pane(at) * lens.from_.zw;
    let s = lens.a.xy;
    var c = tap(p) * 0.125;
    c += (tap(p + s * vec2f(-1.0, -1.0)) + tap(p + s * vec2f(1.0, -1.0)) + tap(p + s * vec2f(-1.0, 1.0)) + tap(p + s)) * 0.125;
    c += (tap(p + s * vec2f(-2.0, 0.0)) + tap(p + s * vec2f(2.0, 0.0)) + tap(p + s * vec2f(0.0, -2.0)) + tap(p + s * vec2f(0.0, 2.0))) * 0.0625;
    c += (tap(p + s * vec2f(-2.0, -2.0)) + tap(p + s * vec2f(2.0, -2.0)) + tap(p + s * vec2f(-2.0, 2.0)) + tap(p + s * 2.0)) * 0.03125;
    return vec4f(c, 1.0);
}
