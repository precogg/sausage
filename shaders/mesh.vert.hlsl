#include "mesh.hlsli"
#include "mesh_io.hlsli"

struct F {
    Surface s;
    float4 clip : SV_Position;
};

F main(Vertex v, Instance i) {
    F o;
    skin(v, i);
    o.s.world = place(i, v.pos);
    o.s.normal = rotate(i.rot, v.normal);
    o.s.uv = v.uv;
    o.s.uv2 = v.uv2;
    o.s.inst = i.inst;
    o.s.param = i.param;
    o.clip = mul(view_proj, float4(o.s.world, 1));
    return o;
}
