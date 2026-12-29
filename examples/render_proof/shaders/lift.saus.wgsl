#include "surface_vert"

@vertex fn main(v: Vertex, i: Instance) -> VertOut {
    var out = mesh_vertex(v, i);
    let mask = textureSampleLevel(tex_3, smp_3, v.uv, 0.0);
    let lift = frame.game[0].x * material.p.x * mask.r;
    out.world += clamp_displacement(vec3f(0.0, lift, 0.0));
    out.extra_0 = mask;
    out.extra_1 = vec4f(lift);
    return project_vertex(out);
}
