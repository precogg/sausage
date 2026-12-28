// What is far away: only the picture, without light or shadow. param_0 is how bright it is.
#include "surface"

@fragment fn main(s: Surface) -> @location(0) vec4f {
    return vec4f(textureSampleGrad(tex_0, smp_0, vec2f(fract(s.uv.x), s.uv.y), dpdx(s.uv), dpdy(s.uv)).rgb * s.param.x, 1.0);
}
