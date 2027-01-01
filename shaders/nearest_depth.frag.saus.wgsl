// The nearest of a pixel's depths, for what reads the scene's depth on the Quest path (ADR 0121). 1 is the near plane, so that is the
// largest. Where no sample was drawn it stays 0. An average would lie between a thing and what is behind it, where nothing is.
#include "screen_in"

@each_view @slot(0) var many: texture_depth_multisampled_2d;

@fragment fn main(screen: ScreenIn) -> @builtin(frag_depth) f32 {
    let px = vec2i(screen.at.xy);
    var nearest = 0.0;
    for (var k = 0; k < i32(textureNumSamples(many)); k++) { nearest = max(nearest, textureLoad(many, px, k)); }
    return nearest;
}
