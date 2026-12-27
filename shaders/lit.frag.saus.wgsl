// The built-in mesh surface: a base colour texture times the colour of the vertices and the tint of the thing (both are in s.color), under the stylised light, as opaque as the texture where that counts.
// Where the vertices glow (ADR 0065) that colour is added as light of its own, which no shadow darkens: as bright as the
// colour, times 1 + p1. Bloom takes it as any light, and fog covers it as all else.
#include "surface"

@fragment fn main(s: Surface) -> @location(0) vec4f {
    let base = textureSample(tex_0, smp_0, s.uv) * s.color;
    var color = light(s, base.rgb, material.p.x) + base.rgb * (s.glow * (1.0 + material.p.y));
    if (material.flags & MAT_ADDITIVE) != 0u {
        color = fogged_light(color, s.world);
    } else if (material.flags & MAT_TRANSPARENT) != 0u {
        color = fogged(color, s.world);
    } else {
        return vec4f(color, 1.0);
    }
    return vec4f(color, base.a);
}
