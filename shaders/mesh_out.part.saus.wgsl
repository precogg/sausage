#include "mesh"

struct VertOut {
    // As Surface in mesh_io.part.saus.wgsl, which cannot be a field here.
    @location(0) @interpolate(perspective, centroid) world: vec3f,
    @location(1) @interpolate(perspective, centroid) normal: vec3f,
    @location(2) @interpolate(perspective, centroid) uv: vec2f,
    @location(3) @interpolate(perspective, centroid) uv2: vec2f,
    @location(4) @interpolate(flat) inst: vec4u,
    @location(5) @interpolate(flat) param: vec4f,
    @location(6) extra_0: vec4f,
    @location(7) @interpolate(flat) extra_1: vec4f,
    @location(8) color: vec4f,
    @location(9) glow: f32,
    @builtin(position) clip: vec4f,
}

fn mesh_vertex(v: Vertex, i: Instance) -> VertOut {
    let posed = skin(v, i);
    return VertOut(place(i, posed.pos), turn_normal(i, posed.normal), v.uv, v.uv2, i.inst + draw.add, param_of(i), vec4f(0.0), vec4f(0.0), color_of(v, i), glow_of(v), vec4f(0.0));
}
