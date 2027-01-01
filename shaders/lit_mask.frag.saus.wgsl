#include "lit"

@fragment fn main(s: Surface) -> @location(0) vec4f {
    let base = textureSample(tex_0, smp_0, s.uv) * s.color * base_factor(material);
    if base.a < material.alpha_cutoff { discard; }
    return lit_color(s, base);
}
