// What a game's vertex shader for meshes includes (ADR 0049). `mesh_vertex(v, i)` gives the vertex as the built-in shader
// places it: shaped by its keys, posed, stretched, turned, turned again and moved by what the frame gives a kept mesh, with
// `param_of(i)`, its glow (ADR 0065), and its color times the tint of the thing. Read `i.param` alone for the kept numbers
// without the frame's; `live_move(i)`, `live_rot(i)` and `live_param(i)` are the frame's (ADR 0060). A shader that does not
// start from `mesh_vertex` places with `skin(v, i)`, `place(i, p)` and `turn_normal(i, n)`, and finds the glow with
// `glow_of(v)` and the color with `color_of(v, i)`.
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
        // For mesh_ink.frag.saus.wgsl. One value for a triangle will do for a line that thin.
        let fog = hull_fog(out.world);
        out.extra_1 = vec4f(hull_light() * (1.0 - fog.a), fog.rgb);
    }
    return out;
}

// The color is white and nothing glows: give the result `.color = color_of(v, i)` and
// `.glow = glow_of(v)` to keep the mesh's own. `v.color` alone is without the tint of the thing.
fn vertex_out(world: vec3f, normal: vec3f, uv: vec2f, uv2: vec2f, inst: vec4u, param: vec4f, extra_0: vec4f, extra_1: vec4f) -> VertOut {
    return project_vertex(VertOut(world, normal, uv, uv2, inst, param, extra_0, extra_1, vec4f(1.0), 0.0, vec4f(0.0)));
}
