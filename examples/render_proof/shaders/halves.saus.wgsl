// Red on the left and p3 of blue on the right: shows that a text effect gets its coordinates and parameters.
#include "text_fx"

@fragment fn main(g: TextGlyph) -> @location(0) vec4f {
    return paint(select(vec3f(0.0, 0.0, g.p.w), vec3f(1.0, 0.0, 0.0), g.glyph_uv.x < 0.5), 1.0);
}
