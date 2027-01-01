// The built-in light on a pattern: param.rgb and white, in inst.x stripes across uv.
#include "surface"

@fragment fn main(s: Surface) -> @location(0) vec4f {
    let c = select(vec3f(0.9), s.param.rgb, fract(s.uv.y * f32(s.inst.x)) < 0.5);
    return vec4f(fogged_solid(light(s, c, material.p.x), s.world), 1.0);
}
