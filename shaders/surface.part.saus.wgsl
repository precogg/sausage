// Include this in a surface shader, a fragment shader for meshes, and write
//
//     @fragment fn main(s: Surface) -> @location(0) vec4f
//
// The result is linear, before the display curve. Its alpha counts only with MAT_TRANSPARENT and MAT_ADDITIVE: return the
// color as it is, not times alpha, and keep alpha from 0 to 1. A material that adds light fades by its alpha, or toward
// black. What is seen through also does its own fog: fogged(color, s.world), or fogged_light(color, s.world) with MAT_ADDITIVE.
// What is solid ends with fogged_solid(color, s.world). That changes nothing but on the Quest path of a headset
// (platform.RenderPath), where a surface without it stands in the fog as if there were none.
//
// A file x.saus.wgsl in a game's assets/ is cooked by itself; hand what platform.Assets.read gives to platform.Render.add_surface. The declarations below are the whole interface, with `frame`
// from frame.part.saus.wgsl: add no resources of your own. `s.color` is the color of the
// vertices times the `tint` of the thing (ADR 0055): a surface that does not multiply by it shows neither, and nothing tells.
// `s.glow` is how much of its color a vertex gives off as light (ADR 0065); the built-in surface adds that color, times 1 + p1, after the light.
#include "frame"
#include "lighting"
#include "mesh_io"
#include "fog"

#include "material"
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
