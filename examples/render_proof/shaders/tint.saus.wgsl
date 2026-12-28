// A game's own unlit surface. It reads one texture slot out of order, a parameter, a flag bit and the instance values.
#include "surface"

@fragment fn main(s: Surface) -> @location(0) vec4f {
    var c = textureSample(tex_3, smp_3, s.uv2).rgb * s.param.rgb * material.p.y;
    if (material.flags & MAT_GAME) != 0u {
        c = c.bgr;
    }
    return vec4f(select(vec3f(0.0), c, s.inst.x == 7u), 1.0);
}
