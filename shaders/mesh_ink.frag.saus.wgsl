// A darkened shade of the surface it outlines, so touching bodies of one colour still read as separate.
// It takes all of a Surface though it reads three of it: Direct3D 12 links it to the vertex shader by register (ADR 0069).
#include "mesh_io"

@slot(0) var base: texture_2d<f32>;
@slot(0) var base_smp: sampler;

@fragment fn main(s: Surface) -> @location(0) vec4f {
    return vec4f(textureSample(base, base_smp, s.uv).rgb * s.color.rgb * 0.3 * s.extra_1.x + s.extra_1.yzw, 1.0);
}
