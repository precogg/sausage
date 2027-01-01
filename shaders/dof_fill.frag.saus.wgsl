// Closes the gaps between the taps of the disc, which small lights would show, and squeezes the light for the last pass.
#include "dof_disc"

@each_view @slot(0) var blurred: texture_2d<f32>;
@each_view @slot(1) var half_scene: texture_2d<f32>;
@each_view @slot(2) var tiles: texture_2d<f32>;
@slot(2) var tiles_smp: sampler;

// lens.a: x: the largest radius; y: 1 for what is before the focus; lens.b: the pane in `tiles`

fn finished(c: vec4f) -> vec4f { return vec4f(squeezed(c.rgb / max(c.a, 1e-4)) * c.a, c.a); }

#include "screen_in"

@fragment fn main(screen: ScreenIn) -> @location(0) vec4f {
    let at = screen.at;
    let here = textureLoad(blurred, vec2i(at.xy), 0);
    var radius = textureLoad(half_scene, vec2i(at.xy), 0).a;
    if lens.a.y > 0.5 {
        let p = lens.b.xy + in_pane(at) * lens.b.zw;
        radius = textureSampleLevel(tiles, tiles_smp, inside(p, lens.b) / vec2f(textureDimensions(tiles)), 0.0).r * lens.a.x;
    }
    if radius < 1.0 { return finished(here); }
    let gap = radius / (f32(rings_for(radius)) + 0.5) * 0.7;
    var sum = here * 2.0;
    for (var i = 0; i < 8; i++) {
        let turn = f32(i) * TURN / 8.0 + 0.3;
        sum += textureLoad(blurred, load_at(at.xy + vec2f(cos(turn), sin(turn)) * gap, lens.from_), 0);
    }
    if lens.a.y > 0.5 { return finished(sum * 0.1); }
    // What the far pass left out stays out.
    return finished(vec4f(sum.rgb / max(sum.a, 1e-4), 1.0) * here.a);
}
