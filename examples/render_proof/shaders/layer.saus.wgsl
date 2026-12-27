// A layer over a pane's finished picture (ADR 0061): squares of 10 px of the target, however large the box is in its own px.
// The even ones are p0.rgb; of the odd ones, those in the top half are clear and those in the bottom half are p1.rgb at alpha p1.w.
#include "ui_fx"

@fragment fn main(f: UiFrag) -> @location(0) vec4f {
    let size = box_px(f);
    let cell = vec2i(floor(f.corner * size / 10.0));
    if (cell.x + cell.y) % 2 == 0 {
        return paint(ui_fx.p0.rgb, 1.0);
    }
    return select(vec4f(0.0), paint(ui_fx.p1.rgb, ui_fx.p1.w), f.corner.y >= 0.5);
}
