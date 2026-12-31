// Shown where a game's own UI effect is missing: bright stripes that nobody overlooks.
#include "ui_fx"

@fragment fn main(f: UiFrag) -> @location(0) vec4f {
    let odd = fract((f.local.x + f.local.y) / 16.0) < 0.5;
    return dress(f, vec4f(select(vec3f(0.03, 0.0, 0.03), vec3f(1.0, 0.0, 0.6), odd), 1.0));
}
