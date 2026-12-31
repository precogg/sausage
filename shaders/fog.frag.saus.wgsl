// Fog over everything solid, blended with alpha. This is the one for the far side of edges, and for all that is no edge.
#include "fog_sides"

#include "screen_in"

@fragment fn main(screen: ScreenIn) -> Fogged {
    let at = screen.at;
    let px = vec2i(at.xy);
    if is_clear(px) {
        discard;
    }
    let sides = sides_at(px);
    if sides.far <= 0.0 {
        discard;
    }
    return Fogged(fog_at(px, sides.far), sides.between);
}
