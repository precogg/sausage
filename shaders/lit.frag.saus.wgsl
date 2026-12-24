// The built-in mesh surface: a base colour texture times the colour of the vertices, under the stylised light, as opaque as the texture where that counts.
#include "surface"

@fragment fn main(s: Surface) -> @location(0) vec4f {
    let base = textureSample(tex_0, smp_0, s.uv) * s.color;
    var color = light(s, base.rgb, material.p.x);
    if (material.flags & MAT_ADDITIVE) != 0u {
        color = fogged_light(color, s.world);
    } else if (material.flags & MAT_TRANSPARENT) != 0u {
        color = fogged(color, s.world);
    } else {
        return vec4f(color, 1.0);
    }
    return vec4f(color, base.a);
}
