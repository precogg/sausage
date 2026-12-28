// The same for text.
#include "text_fx"

@fragment fn main(g: TextGlyph) -> @location(0) vec4f {
    let c = plain(g);
    if c.a < 0.5 {
        discard;
    }
    return c;
}
