// The built-in text.
#include "text_fx"

@fragment fn main(g: TextGlyph) -> @location(0) vec4f {
    return plain(g);
}
