// What is far away: only the picture, without light or shadow. param_0 is how bright it is.
#include "surface"

@fragment fn main(s: Surface) -> @location(0) vec4f {
    return vec4f(textureSample(tex_0, smp_0, s.uv).rgb * s.param.x, 1.0);
}
