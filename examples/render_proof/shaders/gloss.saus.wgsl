// A band of light that runs over a box or a triangle: shows that a UI effect gets its numbers, its clock and its shape.
// params: the band's color, and how wide it is.
#include "ui_fx"

@fragment fn main(f: UiFrag) -> @location(0) vec4f {
    let run = select(fract(ui_fx.time), 0.5, ui_fx.reduced_motion != 0u);
    let away = abs(f.corner.x + f.corner.y * 0.25 - run * 1.25) / max(ui_fx.p0.w, 0.001);
    return dress(f, vec4f(ui_fx.p0.rgb, saturate(1.0 - away)) * vec4f(1.0, 1.0, 1.0, texel_1(f.corner).a));
}
