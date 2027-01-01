// The largest blur before the focus in every tile, as a part of the largest there may be.
#include "lens"

@each_view @slot(0) var half_scene: texture_2d<f32>;

// lens.a: x: the largest radius

#include "screen_in"

@fragment fn main(screen: ScreenIn) -> @location(0) vec4f {
    let at = screen.at;
    let step = lens.from_.zw / lens.to.zw;
    let begin = floor(lens.from_.xy + (at.xy - 0.5 - lens.to.xy) * step);
    let count = vec2i(ceil(step)) + 1;
    var most = 0.0;
    for (var y = 0; y < count.y; y++) {
        for (var x = 0; x < count.x; x++) {
            most = max(most, -textureLoad(half_scene, load_at(begin + vec2f(f32(x), f32(y)), lens.from_), 0).a);
        }
    }
    return vec4f(ceil(most / lens.a.x * 255.0) / 255.0, 0.0, 0.0, 1.0);
}
