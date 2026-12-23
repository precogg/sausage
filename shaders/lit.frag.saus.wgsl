// The built-in mesh surface: a base colour texture under the stylised light.
#include "surface"

@fragment fn main(s: Surface) -> @location(0) vec4f {
    return vec4f(light(s, textureSample(tex_0, smp_0, s.uv).rgb, material.p.x), 1.0);
}
