// Ink on edges and folds, blended with alpha. Its depth is between the two sides so MSAA samples on the nearer one stay clear.
#include "crease"

struct Out {
    @location(0) color: vec4f,
    @builtin(frag_depth) depth: f32,
}

@fragment fn main(screen: ScreenIn) -> Out {
    let c = crease_at(screen);
    return Out(c.color, c.depth);
}
