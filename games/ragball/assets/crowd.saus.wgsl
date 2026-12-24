#include "surface_vert"

// One instance per supporter. UV2 marks the shoulder pivot of each arm.
@vertex fn main(v: Vertex, i: Instance) -> VertOut {
    let show = frame.game[0];
    let team = select(show.y, show.z, i.inst.x == 1u);
    let hype = show.x * show.x * select(0.15, 1.0, i.param.w < show.x);
    let mood = select(hype, team, team >= 0.0);
    let beat = abs(sin(frame.time.x * bitcast<f32>(i.inst.z) + bitcast<f32>(i.inst.w)));
    var raised = v;
    if v.uv2.y > 0.0 && mood > 0.5 {
        let angle = sign(v.uv2.x) * (1.65 + 0.66 * beat) * mood;
        let turn = mat2x2f(cos(angle), sin(angle), -sin(angle), cos(angle));
        raised.pos = vec3f(v.uv2 + turn * (v.pos.xy - v.uv2), v.pos.z);
        raised.normal = vec3f(turn * v.normal.xy, v.normal.z);
    }
    var out = mesh_vertex(raised, i);
    out.world.y += beat * 0.55 * mood;
    let shirt = all(v.uv < vec2f(0.25));
    out.param = vec4f(select(vec3f(1.0), i.param.rgb, shirt),
        select(0.0, show.w * beat * beat * 0.32, shirt && team > 0.5));
    return project_vertex(out);
}
