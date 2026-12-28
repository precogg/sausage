#include "surface_vert"
#include "pitch"

@vertex fn main(v: Vertex, i: Instance) -> VertOut {
    var out = mesh_vertex(v, i);
    let root = i.pos + vec3f(v.uv.x, 0.0, v.uv.y);
    let uv = root.xz / (2.0 * HALF) + 0.5;
    let mask = textureSampleLevel(tex_0, smp_0, uv, 0.0).r;
    let fade = 1.0 - smoothstep(material.p.x, material.p.y, distance(root, frame.eye.xyz));
    let cut = smoothstep(0.065, 0.14, field_lines(root.xz));
    let growth = fade * mask * cut * smoothstep(3.29, 3.43, length(root.xz));
    let breeze = sin(dot(root.xz, vec2f(1.7, 0.8)) + frame.time.x * 2.3);
    let lean = vec3f(0.19 + breeze * 0.21, 0.0, breeze * 0.11);
    out.world = root + (v.pos - vec3f(v.uv.x, 0.0, v.uv.y) + lean * v.pos.y) * growth;
    out.normal = normalize(vec3f(-lean.x, 1.0, -lean.z));
    out.extra_0.x = v.pos.y * 10.0;
    out.extra_1.x = meadow_stripe(root.xz);
    return project_vertex(out);
}
// A trial of CI, not to be merged.
