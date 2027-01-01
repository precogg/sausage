// Shown where a game's own post effect is missing or broken: the scene as it is, with a striped bar along the top of the pane that
// nobody overlooks.
#include "post_fx"

@fragment fn main(screen: ScreenIn) -> @location(0) vec4f {
    let here = scene_pixel(pane_uv(screen.at.xy));
    let px = screen.at.xy - frame.viewport.zw;
    if px.y >= max(3.0, 0.02 * frame.viewport.y) { return here; }
    let odd = fract((px.x + px.y) / 16.0) < 0.5;
    return vec4f(select(vec3f(0.03, 0.0, 0.03), vec3f(1.0, 0.0, 0.6), odd), 1.0);
}
