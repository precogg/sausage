// Gives every tile the largest blur of all that may reach into it, first along rows and then along columns.
#include "lens"

@each_view @slot(0) var tiles: texture_2d<f32>;

// lens.a: xy: the way; z: how many tiles to each side

#include "screen_in"

@fragment fn main(screen: ScreenIn) -> @location(0) vec4f {
    let at = screen.at;
    var most = 0.0;
    let n = i32(lens.a.z);
    for (var i = -n; i <= n; i++) {
        most = max(most, textureLoad(tiles, load_at(at.xy + lens.a.xy * f32(i), lens.from_), 0).r);
    }
    return vec4f(most, 0.0, 0.0, 1.0);
}
