#include "surface"

// Pair with lift to inspect displacement. Red indicates a displacement beyond the bound.
@fragment fn main(s: Surface) -> @location(0) vec4f {
    return vec4f(displacement_heat(s.extra_1.x, material.pad_bounds) * s.extra_0.r, 1.0);
}
