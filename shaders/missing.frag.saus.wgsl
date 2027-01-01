// Shown where a game's own surface is missing: bright stripes that nobody overlooks.
#include "surface"

@fragment fn main(s: Surface) -> @location(0) vec4f {
    let odd = fract((s.world.x + s.world.y + s.world.z) * 2.0) < 0.5;
    return vec4f(fogged_solid(select(vec3f(0.03, 0.0, 0.03), vec3f(1.0, 0.0, 0.6), odd), s.world), 1.0);
}
