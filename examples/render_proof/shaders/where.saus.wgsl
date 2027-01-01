// A post effect that shows where things are: red at a height of 0, and green for how far ahead of the camera, 4 m being 1.
#include "post_fx"

@fragment fn main(screen: ScreenIn) -> @location(0) vec4f {
    let uv = pane_uv(screen.at.xy);
    return vec4f(select(0.0, 1.0, abs(world_at(uv).y) < 0.01 && depth_at(uv) > 0.0), metres_at(uv) * 0.25, 0.0, 1.0);
}
