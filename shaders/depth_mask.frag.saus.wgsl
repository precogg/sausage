#include "mesh_io"
#include "material"

@slot(0) var tex_0: texture_2d<f32>;
@slot(0) var smp_0: sampler;
@slot(0) var<uniform> material: Material;

@fragment fn main(s: Surface) {
    let alpha = textureSample(tex_0, smp_0, s.uv).a * s.color.a * base_factor(material).a;
    if alpha < material.alpha_cutoff { discard; }
}
