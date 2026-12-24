// The built-in mesh surface: a base colour texture under the stylised light, as opaque as the texture where that counts.
#include "surface"

@fragment fn main(s: Surface) -> @location(0) vec4f {
    let base = textureSample(tex_0, smp_0, s.uv);
    let clear = (material.flags & (MAT_TRANSPARENT | MAT_ADDITIVE)) != 0u;
    return vec4f(light(s, base.rgb, material.p.x), select(1.0, base.a, clear));
}
