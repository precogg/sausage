// Fog over everything solid, blended with alpha. This is the one for the far side of edges, and for all that is no edge.
#include "fog_sides"

@fragment fn main(@builtin(position) at: vec4f) -> Fogged {
    let px = vec2i(at.xy);
    let sides = sides_at(px);
    if sides.far <= 0.0 {
        discard;
    }
    return Fogged(fog_at(px, sides.far), sides.between);
}
