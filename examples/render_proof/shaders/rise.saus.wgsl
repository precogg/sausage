// A game's vertex shader that reads the numbers of an instance, with what the frame adds to those of a kept mesh (ADR 0060).
#include "surface_vert"

@vertex fn main(v: Vertex, i: Instance) -> VertOut {
    var out = mesh_vertex(v, i);
    out.world += clamp_displacement(vec3f(0.0, param_of(i).w * 0.5, 0.0));
    return project_vertex(out);
}
