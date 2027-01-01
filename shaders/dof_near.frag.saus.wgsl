// What lies before the focus, blurred over what is behind it. A tap counts by how much light a disc of its size brings here.
// Premultiplied.
#include "dof_disc"

@each_view @slot(0) var half_scene: texture_2d<f32>;
@each_view @slot(1) var tiles: texture_2d<f32>;
@slot(1) var tiles_smp: sampler;

// lens.a: x: the largest radius; lens.b: the pane in `tiles`

#include "screen_in"

@fragment fn main(screen: ScreenIn) -> @location(0) vec4f {
    let at = screen.at;
    let p = lens.b.xy + in_pane(at) * lens.b.zw;
    let radius = textureSampleLevel(tiles, tiles_smp, inside(p, lens.b) / vec2f(textureDimensions(tiles)), 0.0).r * lens.a.x;
    if radius < 0.1 { return vec4f(0.0); }
    let rings = rings_for(radius);
    let reach = max(radius, 1.0);
    let gap = reach / (f32(rings) + 0.5);
    let share = reach * reach / taps_of(rings);
    var sum = vec4f(0.0);
    for (var ring = 0; ring <= rings; ring++) {
        let taps = max(ring * 8, 1);
        let d = gap * f32(ring);
        let turn = TURN / f32(taps);
        let by = vec2f(cos(turn), sin(turn));
        var way = vec2f(cos(f32(ring) * 2.4), sin(f32(ring) * 2.4)) * d;
        for (var i = 0; i < taps; i++) {
            let s = textureLoad(half_scene, load_at(at.xy + way, lens.from_), 0);
            let r = max(-s.a, 1.0);
            sum += vec4f(s.rgb, 1.0) * saturate(r - d + 0.5) * saturate(-s.a * 1.5) * share / (r * r);
            way = vec2f(way.x * by.x - way.y * by.y, way.x * by.y + way.y * by.x);
        }
    }
    // Half at the edge of a wide thing, and whole only as far inside as it is blurred.
    let cover = saturate(sum.a);
    return vec4f(sum.rgb / max(sum.a, 1e-4) * cover, cover);
}
