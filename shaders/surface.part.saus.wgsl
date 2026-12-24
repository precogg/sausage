// Include this in a surface shader, a fragment shader for meshes, and write
//
//     @fragment fn main(s: Surface) -> @location(0) vec4f
//
// The result is linear, before the display curve. Its alpha counts only with MAT_TRANSPARENT and MAT_ADDITIVE: return the
// color as it is, not times alpha, and keep alpha from 0 to 1. A material that adds light fades by its alpha, or toward
// black. What is seen through also does its own fog: fogged(color, s.world), or fogged_light(color, s.world) with MAT_ADDITIVE. A file x.saus.wgsl in a game's assets/ is cooked by itself; hand what
// platform.Assets.read gives to platform.Render.add_surface. The declarations below are the whole interface, with `frame`
// from frame.part.saus.wgsl: add no resources of your own.
#include "frame"
#include "lighting"
#include "mesh_io"
#include "fog"

// The MaterialDesc. The flags are as the renderer took them: with MAT_ADDITIVE never MAT_TRANSPARENT too, and with either
// always MAT_NO_OUTLINE and MAT_NO_SHADOW.
struct Material {
    p: vec4f, // p0..p3
    q: vec4f, // p4..p7
    r: vec4f, // p8..p11
    flags: u32,
}

const MAT_TRANSPARENT: u32 = 0x400u;
const MAT_ADDITIVE: u32 = 0x800u;
const MAT_DOUBLE_SIDED: u32 = 0x1000u;
const MAT_GAME: u32 = 0x10000u; // this bit and those above are yours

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

// The normal of the side that is seen, of length 1.
fn seen_normal(s: Surface) -> vec3f {
    return normalize(select(-s.normal, s.normal, s.front));
}

// The built-in light on a colour of the shader's choosing.
fn light(s: Surface, albedo: vec3f, shine: f32) -> vec3f {
    let n = seen_normal(s);
    return stylised_light(albedo, n, normalize(frame.eye.xyz - s.world), shine, sun_visible(s.world, n));
}
