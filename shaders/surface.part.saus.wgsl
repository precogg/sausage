// Include this in a surface shader, a fragment shader for meshes, and write
//
//     @fragment fn main(s: Surface) -> @location(0) vec4f
//
// The result is linear, before the display curve. A file x.saus.wgsl in a game's assets/ is cooked by itself; hand what
// platform.Assets.read gives to platform.Render.add_surface. The declarations below are the whole interface, with `frame`
// from frame.part.saus.wgsl: add no resources of your own.
#include "frame"
#include "lighting"
#include "mesh_io"

// The MaterialDesc.
struct Material {
    p: vec4f, // p0..p3
    flags: u32,
}

@slot(1) var<uniform> material: Material;

// White where the material names no texture. They sample as linear light unless loaded with srgb off.
@slot(1) var tex_0: texture_2d<f32>; // the outline is a darker shade of this one
@slot(1) var smp_0: sampler;
@slot(2) var tex_1: texture_2d<f32>;
@slot(2) var smp_1: sampler;
@slot(3) var tex_2: texture_2d<f32>;
@slot(3) var smp_2: sampler;
@slot(4) var tex_3: texture_2d<f32>;
@slot(4) var smp_3: sampler;

// The built-in light on a colour of the shader's choosing.
fn light(s: Surface, albedo: vec3f, shine: f32) -> vec3f {
    let n = normalize(s.normal);
    return stylised_light(albedo, n, normalize(frame.eye.xyz - s.world), shine, sun_visible(s.world, n));
}
