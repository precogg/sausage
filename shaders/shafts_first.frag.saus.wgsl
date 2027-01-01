// The light that comes past things: the sky near the sun, black where anything is in front of it.
#include "lens"

@each_view @slot(0) var scene: texture_2d<f32>;
@slot(0) var scene_smp: sampler;
@each_view @slot(1) var depth_map: texture_depth_2d;

// lens.a: xy: the sun's place in the pane, 0 to 1 and beyond; z: the pane's width by its height; w: exposure

#include "screen_in"

@fragment fn main(screen: ScreenIn) -> @location(0) vec4f {
    let at = screen.at;
    let uv = in_pane(at);
    let p = lens.from_.xy + uv * lens.from_.zw;
    let step = lens.from_.zw / lens.to.zw * 0.25;
    var open = 0.0;
    for (var i = 0; i < 16; i++) {
        let to = (vec2f(f32(i & 3), f32(i >> 2)) - 1.5) * step;
        if textureLoad(depth_map, load_at(p + to, lens.from_), 0) <= 0.0 { open += 0.0625; }
    }
    if open == 0.0 { return vec4f(0.0, 0.0, 0.0, 1.0); }
    var sky = 0.0;
    for (var i = 0; i < 4; i++) {
        let to = (vec2f(f32(i & 1), f32(i >> 1)) - 0.5) * 2.0 * step;
        sky += luma(safe(textureSampleLevel(scene, scene_smp, inside(p + to, lens.from_) / vec2f(textureDimensions(scene)), 0.0).rgb)) * 0.25 * lens.a.w;
    }
    // The bigger the disc of light, the softer the rays.
    let d = length((uv - lens.a.xy) * vec2f(lens.a.z, 1.0));
    let glow = 0.55 * exp(-d * d * 18.0) + 0.12 * exp(-d * d * 4.0);
    return vec4f(vec3f(open * glow * sky / (sky + 0.3)), 1.0);
}
