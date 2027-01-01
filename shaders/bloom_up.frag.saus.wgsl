// A smaller copy, smoothed, to add to the next larger one.
#include "lens"

@each_view @slot(0) var smaller: texture_2d<f32>;
@slot(0) var smaller_smp: sampler;

// lens.a: xy: from one tap to the next, in texels of the smaller one; z: how much it counts

fn tap(p: vec2f) -> vec3f { return textureSampleLevel(smaller, smaller_smp, inside(p, lens.from_) / vec2f(textureDimensions(smaller)), 0.0).rgb; }

#include "screen_in"

@fragment fn main(screen: ScreenIn) -> @location(0) vec4f {
    let at = screen.at;
    let p = lens.from_.xy + in_pane(at) * lens.from_.zw;
    let s = lens.a.xy;
    var c = tap(p) * 0.25;
    c += (tap(p + s * vec2f(-1.0, 0.0)) + tap(p + s * vec2f(1.0, 0.0)) + tap(p + s * vec2f(0.0, -1.0)) + tap(p + s * vec2f(0.0, 1.0))) * 0.125;
    c += (tap(p + s * vec2f(-1.0, -1.0)) + tap(p + s * vec2f(1.0, -1.0)) + tap(p + s * vec2f(-1.0, 1.0)) + tap(p + s)) * 0.0625;
    return vec4f(c * lens.a.z, 1.0);
}
