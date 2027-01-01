// What lies behind the focus, blurred. What is in focus or before it is left out: it neither bleeds into the blur nor is
// blurred. Under a thing before the focus is what is beside it, as that thing gets thin and nothing else is known. Alpha is 0
// where there is neither.
#include "dof_disc"

@each_view @slot(0) var half_scene: texture_2d<f32>;

#include "screen_in"

@fragment fn main(screen: ScreenIn) -> @location(0) vec4f {
    let at = screen.at;
    let here = textureLoad(half_scene, vec2i(at.xy), 0);
    let under = here.a < -0.25;
    if here.a <= 0.0 && !under { return vec4f(0.0); }
    let radius = select(here.a, 2.0 - here.a, under);
    let rings = rings_for(radius);
    let gap = radius / (f32(rings) + 0.5);
    var sum = select(vec4f(here.rgb, 1.0), vec4f(0.0), under);
    for (var ring = 1; ring <= rings; ring++) {
        let taps = ring * 8;
        let d = gap * f32(ring);
        let turn = TURN / f32(taps);
        let by = vec2f(cos(turn), sin(turn));
        var way = vec2f(cos(f32(ring) * 2.4), sin(f32(ring) * 2.4)) * d;
        for (var i = 0; i < taps; i++) {
            let s = textureLoad(half_scene, load_at(at.xy + way, lens.from_), 0);
            let behind = saturate(min(s.a, here.a) - d + 1.0) * saturate(s.a * 4.0);
            // Only what is well behind it, which may be before the focus too.
            let beside = saturate((s.a - here.a) / abs(here.a) * 2.0 - 0.5) / (1.0 + d * d);
            sum += vec4f(select(s.rgb, squeezed(s.rgb), under), 1.0) * select(behind, beside, under);
            way = vec2f(way.x * by.x - way.y * by.y, way.x * by.y + way.y * by.x);
        }
    }
    if sum.a <= 0.0 { return vec4f(0.0); }
    let c = sum.rgb / sum.a;
    return vec4f(select(c, stretched(c), under), 1.0);
}
