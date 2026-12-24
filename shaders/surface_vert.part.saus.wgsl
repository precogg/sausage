#include "mesh_out"
#include "hull"
#include "material"

@slot(2) var<uniform> material: Material;

// White where the material names no texture. They sample as linear light unless loaded with srgb off.
@slot(0) var tex_0: texture_2d<f32>; // the outline is a darker shade of this one
@slot(0) var smp_0: sampler;
@slot(1) var tex_1: texture_2d<f32>;
@slot(1) var smp_1: sampler;
@slot(2) var tex_2: texture_2d<f32>;
@slot(2) var smp_2: sampler;
@slot(3) var tex_3: texture_2d<f32>;
@slot(3) var smp_3: sampler;

const PASS_SCENE: u32 = 0u;
const PASS_DEPTH: u32 = 1u;
const PASS_SHADOW: u32 = 2u;
const PASS_BATCH: u32 = 3u;
const PASS_INK: u32 = 4u;

// Optional world-space limit. With no padding, only zero displacement is within bounds.
fn clamp_displacement(delta: vec3f) -> vec3f {
    let n = length(delta);
    if n > material.pad_bounds { return delta * (material.pad_bounds / n); }
    return delta;
}

fn project_vertex(vertex: VertOut) -> VertOut {
    var out = vertex;
    out.clip = frame.view_proj * vec4f(out.world, 1.0);
    if draw.pass_id == PASS_INK {
        out.clip = hull_clip(out.clip, out.normal);
        out.extra_1.x = hull_light();
    }
    return out;
}

// The color is white: give the result `.color = v.color` to keep the mesh's own.
fn vertex_out(world: vec3f, normal: vec3f, uv: vec2f, uv2: vec2f, inst: vec4u, param: vec4f, extra_0: vec4f, extra_1: vec4f) -> VertOut {
    return project_vertex(VertOut(world, normal, uv, uv2, inst, param, extra_0, extra_1, vec4f(1.0), vec4f(0.0)));
}
