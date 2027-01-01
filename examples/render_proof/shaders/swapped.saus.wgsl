// A post effect without a texture or a parameter: it swaps red and blue, which nothing after it undoes.
#include "post_fx"

@fragment fn main(screen: ScreenIn) -> @location(0) vec4f { return scene_pixel(pane_uv(screen.at.xy)).bgra; }
