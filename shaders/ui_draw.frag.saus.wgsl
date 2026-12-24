// The built-in look of the 2D draw list.
#include "ui_fx"

@fragment fn main(f: UiFrag) -> @location(0) vec4f {
    return plain(f);
}
