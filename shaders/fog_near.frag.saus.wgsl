// The fog on the near side of edges.
#include "fog_sides"

#include "screen_in"

@fragment fn main(screen: ScreenIn) -> Fogged {
    let at = screen.at;
    let px = vec2i(at.xy);
    // What is before an edge is at least as near as this.
    if depth_at(px) >= clear_to(px) {
        discard;
    }
    let sides = sides_at(px);
    if sides.between >= 1.0 {
        discard;
    }
    return Fogged(fog_at(px, sides.near), sides.between);
}
