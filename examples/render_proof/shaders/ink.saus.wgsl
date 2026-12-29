// A text effect that paints the letters in the color p0, p1, p2, with their own edge, and no outline.
#include "text_fx"

@fragment fn main(g: TextGlyph) -> @location(0) vec4f {
    return paint(g.p.xyz, g.color.a * covered(g, 0.0));
}
