#include "surface_vert"

// One motion per fan. inst.xy select the team and body part, zw hold speed and phase.
@vertex fn main(v: Vertex, i: Instance) -> VertOut {
    var out = mesh_vertex(v, i);
    let show = frame.game[0];
    let team = select(show.y, show.z, i.inst.x == 1u);
    let hype = show.x * show.x * select(0.15, 1.0, i.param.w < show.x);
    let mood = select(hype, team, team >= 0.0);
    let beat = abs(sin(frame.time.x * bitcast<f32>(i.inst.z) + bitcast<f32>(i.inst.w)));
    let hand = i.inst.y == 2u;
    if hand && mood <= 0.5 {
        // A collapsed sphere still has distinct normals. Give every corner the
        // same normal so the ink pass cannot expand the hidden hand again.
        out.world = i.pos;
        out.normal = vec3f(0.0, 1.0, 0.0);
    } else {
        out.world.y += beat * 0.55 * mood * select(1.0, 1.9, hand);
    }
    // Only celebrating shirts light up. The toon surface takes glow in param.w.
    out.param.w = select(0.0, show.w * beat * beat * 0.32, i.inst.y == 0u && team > 0.5);
    return project_vertex(out);
}
