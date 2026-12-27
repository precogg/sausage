#include "surface_vert"

@vertex fn main(v: Vertex, i: Instance) -> VertOut {
    var out = mesh_vertex(v, i);
    out.world.y += sin(frame.time.x + i.pos.x * 0.2) * 0.5;
    return project_vertex(out);
}
