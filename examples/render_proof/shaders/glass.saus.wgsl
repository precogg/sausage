// Unlit and in one color: param, with its alpha. The back has red and blue swapped.
#include "surface"

@fragment fn main(s: Surface) -> @location(0) vec4f {
    return select(s.param.bgra, s.param, s.front);
}
