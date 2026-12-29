// Fog over everything solid when the scene has one sample per pixel and no depth attachment.
#include "pane"
#include "fog"

#include "screen_in"

@fragment fn main(screen: ScreenIn) -> @location(0) vec4f {
    let px = vec2i(screen.at.xy);
    let depth = depth_at(px);
    if depth <= 0.0 {
        discard;
    }
    return fog_to(frame.eye.xyz + ray_through(pane_uv(vec2f(px) + 0.5)) * metres_of(depth));
}
