// Asks for more than a surface gets, to be refused.
#include "surface"

struct Extra {
    extra: vec4f,
}

@slot(2) var<uniform> more: Extra;

@fragment fn main(s: Surface) -> @location(0) vec4f {
    return more.extra;
}
