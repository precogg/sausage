// Fills a pane before its scene, so an inset pane covers the one below it.
#include "frame"

@fragment fn main() -> @location(0) vec4f {
    return vec4f(frame.sky.rgb, 1.0);
}
