#include "mesh_io"
#include "material"

@slot(0) var tex_0: texture_2d<f32>;
@slot(0) var smp_0: sampler;
@slot(0) var<uniform> material: Material;

@fragment fn main(s: Surface) -> @location(0) vec4f {
    let base = textureSample(tex_0, smp_0, s.uv) * s.color;
    if base.a * base_factor(material).a < material.alpha_cutoff { discard; }
    return vec4f(base.rgb * 0.3 * s.extra_1.x + s.extra_1.yzw, 1.0);
}
