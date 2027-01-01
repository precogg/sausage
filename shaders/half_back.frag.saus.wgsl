// Puts a post effect that was drawn at half size back into the picture, on the Quest path (ADR 0121). Of the four small pixels around
// one, those count that were worked out for a place as far away as this one, so that fog behind a thing does not run over its edge.
#include "frame"
#include "screen_in"

@each_view @slot(0) var few: texture_2d<f32>;
@each_view @slot(1) var scene_depth: texture_depth_2d;

// The part of the distance that still counts as the same: what lies aslant changes that much from one small pixel to the next.
const ALIKE: f32 = 0.05;

fn metres_in(px: vec2i) -> f32 { return metres_of(textureLoad(scene_depth, px, 0)); }

@fragment fn main(screen: ScreenIn) -> @location(0) vec4f {
    let last = vec2i(textureDimensions(scene_depth)) - 1;
    let last_small = vec2i(textureDimensions(few)) - 1;
    let here = metres_in(vec2i(screen.at.xy));
    // A small pixel lies over two by two, and the last one of an odd side over what is left.
    let at = screen.at.xy * 0.5 - 0.5;
    let first = floor(at);
    let part = at - first;
    var sum = vec4f(0.0);
    var all = 0.0;
    for (var k = 0; k < 4; k++) {
        let step = vec2i(k & 1, k >> 1u);
        let texel = clamp(vec2i(first) + step, vec2i(0), last_small);
        // The pixel whose depth the effect read there: pane_pixel of post_fx.part.saus.wgsl.
        let read = min(texel * 2 + 1, last);
        let apart = max(abs(metres_in(read) - here) / here - ALIKE, 0.0);
        let near = mix(1.0 - part, part, vec2f(step));
        // Never none: when nothing around is as far away as this, the nearest to it is taken.
        let weight = (near.x * near.y + 1e-3) / ((1e-3 + apart) * (1e-3 + apart));
        sum += textureLoad(few, texel, 0) * weight;
        all += weight;
    }
    return sum / all;
}
