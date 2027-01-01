// How far out of focus something is. The same in every pass that has a depth to read:
// lens.a: x: the largest radius, in what the pass counts in; y: how many pixels a thing's color reaches past its depth
// lens.b: x: near plane; y: far plane; z: focus begins; w: focus ends (m)
#include "lens"

@each_view @slot(1) var depth_map: texture_depth_2d;

fn metres_at(depth: f32) -> f32 { return lens.b.x * lens.b.y / (lens.b.x + depth * (lens.b.y - lens.b.x)); }

// As a thin lens has it: the blur goes with the difference of the inverse distances. Behind the focus it nears 1; before the
// focus it is negative and reaches -1 at half the distance.
fn unfocused(depth: f32) -> f32 {
    let m = metres_at(depth);
    if m > lens.b.w { return 1.0 - lens.b.w / m; }
    if m < lens.b.z { return max(1.0 - lens.b.z / m, -1.0); }
    return 0.0;
}

fn radius_at(p: vec2f) -> f32 { return unfocused(textureLoad(depth_map, load_at(p, lens.from_), 0)) * lens.a.x; }

// What is nearest around a pixel, up to where its color may reach: in the depth an edge has no ink, and no share of a pixel that
// has several samples. xy: the way there; z: its radius. The same as here, and no way, if nothing is nearer.
fn nearest_to(p: vec2f, radius: f32) -> vec3f {
    var out = vec3f(0.0, 0.0, radius);
    var ways = array(vec2f(1.0, 0.0), vec2f(-1.0, 0.0), vec2f(0.0, 1.0), vec2f(0.0, -1.0));
    for (var i = 0; i < 4; i++) {
        for (var k = 1.0; k <= lens.a.y; k += 1.0) {
            let r = radius_at(p + ways[i] * k);
            if r < out.z { out = vec3f(ways[i], r); }
        }
    }
    return out;
}
