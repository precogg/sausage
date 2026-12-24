#include "mesh"

struct Out {
    // As Surface in mesh_io.part.saus.wgsl, which cannot be a field here.
    @location(0) world: vec3f,
    @location(1) normal: vec3f,
    @location(2) uv: vec2f,
    @location(3) uv2: vec2f,
    @location(4) @interpolate(flat) inst: vec4u,
    @location(5) @interpolate(flat) param: vec4f,
    @builtin(position) clip: vec4f,
}

@vertex fn main(v: Vertex, i: Instance) -> Out {
    let posed = skin(v, i);
    let world = place(i, posed.pos);
    return Out(world, rotate(i.rot, posed.normal), v.uv, v.uv2, i.inst + draw.add, i.param, frame.view_proj * vec4f(world, 1.0));
}
