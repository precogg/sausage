// The shape of a mask, for the stencil: where the built-in look is at least half opaque.
#include "ui_fx"

@fragment fn main(f: UiFrag) -> @location(0) vec4f {
    let c = plain(f);
    if c.a < 0.5 {
        discard;
    }
    return c;
}
