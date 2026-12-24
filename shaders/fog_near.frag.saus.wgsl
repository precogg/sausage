// The fog on the near side of edges.
#include "fog_sides"

@fragment fn main(@builtin(position) at: vec4f) -> Fogged {
    let px = vec2i(at.xy);
    let sides = sides_at(px);
    if sides.between >= 1.0 {
        discard;
    }
    return Fogged(fog_at(px, sides.near), sides.between);
}
