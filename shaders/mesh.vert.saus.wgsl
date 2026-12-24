#include "mesh_out"

@vertex fn main(v: Vertex, i: Instance) -> VertOut {
    var out = mesh_vertex(v, i);
    out.clip = frame.view_proj * vec4f(out.world, 1.0);
    return out;
}
