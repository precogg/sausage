#include "mesh"

struct VertOut {
    // As Surface in mesh_io.part.saus.wgsl, which cannot be a field here.
    @location(0) world: vec3f,
    @location(1) normal: vec3f,
    @location(2) uv: vec2f,
    @location(3) uv2: vec2f,
    @location(4) @interpolate(flat) inst: vec4u,
    @location(5) @interpolate(flat) param: vec4f,
    @location(6) extra_0: vec4f,
    @location(7) @interpolate(flat) extra_1: vec4f,
    @location(8) color: vec4f,
    @builtin(position) clip: vec4f,
}

fn mesh_vertex(v: Vertex, i: Instance) -> VertOut {
    let posed = skin(v, i);
    return VertOut(place(i, posed.pos), rotate(i.rot, posed.normal), v.uv, v.uv2, i.inst + draw.add, i.param, vec4f(0.0), vec4f(0.0), v.color, vec4f(0.0));
}
