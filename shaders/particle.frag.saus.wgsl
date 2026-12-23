// Particles and ribbons: a picture in a color, unlit, that thins out where it is about to cut into the scene.
#include "vfx"
#include "particle_io"

@slot(0) var depth: texture_depth_2d;
@slot(1) var tex: texture_2d<f32>;
@slot(1) var tex_smp: sampler;

@fragment fn main(f: Out) -> @location(0) vec4f {
    var color = f.color;
    if f.how.y != 0u {
        color.a *= saturate((metres_ahead(textureLoad(depth, vec2i(f.clip.xy), 0)) - f.metres) / lens.range.z);
        // And where it is about to pass through the camera.
        color.a *= saturate((f.metres - lens.range.x) / lens.range.z);
    }
    return blended(textureSample(tex, tex_smp, f.uv), color, f.how.x);
}
