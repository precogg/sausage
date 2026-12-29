// Fills what the scene left open, with one color or a gradient. Its depth is that of the far plane, so it covers nothing.
#include "sky_color"
#include "fog"

#include "screen_in"

@fragment fn main(screen: ScreenIn) -> @location(0) vec4f {
    let at = screen.at;
    let dir = normalize(ray_through(pane_uv(at.xy)));
    var color = frame.sky.rgb;
    if frame.sky_zenith.w == SKY_GRADIENT {
        color = gradient_color(dir.y);
    }
    return vec4f(sky_fogged(sky_hazed(color * frame.sky_ground.w, dir.y, 1.0), dir), 1.0);
}
