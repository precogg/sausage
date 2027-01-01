// Draws the light out along the way to the sun. The first time in long steps, the second in short ones that fill them.
#include "lens"

@each_view @slot(0) var light: texture_2d<f32>;
@slot(0) var light_smp: sampler;

// lens.a: xy: the sun's place in the pane; z: the pane's width by its height; w: how long the rays are, in heights of the pane
// lens.b: rgb: what the light is multiplied by; w: which part of the way the steps cover
// lens.c: x: how much weaker the light is at the far end

const STEPS: i32 = 12;

#include "screen_in"

@fragment fn main(screen: ScreenIn) -> @location(0) vec4f {
    let at = screen.at;
    let uv = in_pane(at);
    let way = lens.a.xy - uv;
    let whole = length(way * vec2f(lens.a.z, 1.0));
    let go = way * min(1.0, lens.a.w / max(whole, 1e-4)) * lens.b.w;
    let size = vec2f(textureDimensions(light));
    var sum = 0.0;
    var weights = 0.0;
    for (var i = 0; i < STEPS; i++) {
        let t = (f32(i) + 0.5) / f32(STEPS);
        let w = 1.0 - lens.c.x * t;
        sum += textureSampleLevel(light, light_smp, inside(lens.from_.xy + (uv + go * t) * lens.from_.zw, lens.from_) / size, 0.0).r * w;
        weights += w;
    }
    return vec4f(lens.b.rgb * sum / weights, 1.0);
}
