// A pane that wants nothing, as it is.
@each_view @slot(0) var scene: texture_2d<f32>;

#include "screen_in"

@fragment fn main(screen: ScreenIn) -> @location(0) vec4f {
    let at = screen.at;
    return textureLoad(scene, vec2i(at.xy), 0);
}
