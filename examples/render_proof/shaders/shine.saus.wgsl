// Only the highlights of the lamps, for a test of how strongly each gleams (ADR 0061).
#include "surface"

@fragment fn main(s: Surface) -> @location(0) vec4f {
    return vec4f(lamp_shine(s.world, seen_normal(s), normalize(frame.eye.xyz - s.world), 4.0), 1.0);
}
