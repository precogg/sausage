// Particles and ribbons without a depth attachment: depth-tested against the scene's depth texture.
#include "fog"
#include "vfx_blend"
#include "particle_io"

@each_view @slot(0) var depth: texture_depth_2d;
@slot(1) var tex: texture_2d<f32>;
@slot(1) var tex_smp: sampler;

const SOFT_METRES: f32 = 0.35; // over which it thins out

@fragment fn main(f: Out) -> @location(0) vec4f {
    let scene_z = textureLoad(depth, vec2i(f.clip.xy), 0);
    if f.clip.z < scene_z {
        discard;
    }
    var color = f.color;
    if f.how.y != 0u {
        color.a *= saturate((metres_of(scene_z) - f.metres) / SOFT_METRES);
        // And where it is about to pass through the camera.
        color.a *= saturate((f.metres - frame.eye.w) / SOFT_METRES);
    }
    let out = blended(textureSample(tex, tex_smp, f.uv), color, f.how.x);
    if frame.fog_range.x == 0.0 {
        return out;
    }
    // Premultiplied, so the fog's color counts by how much is covered: light that is added only gets less.
    let fog = fog_to(frame.eye.xyz + ray_through(pane_uv(f.clip.xy)) * f.metres);
    return vec4f(out.rgb * (1.0 - fog.a) + fog.rgb * fog.a * out.a, out.a);
}
