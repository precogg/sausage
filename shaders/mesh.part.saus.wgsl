// A cooked mesh vertex and the platform.DrawMesh it is drawn with, laid out in packages/render/src/pipelines.blood.
#include "frame"

struct Draw {
    skinned: u32, // 0: the mesh has no joints
}

@slot(1) var<uniform> draw: Draw;

// Every skinned figure's joints this frame, as rows of 3x4 matrices (platform.JointMatrix).
@slot(0) var<storage, read> joint_rows: array<vec4f>;

struct Vertex {
    @location(0) pos: vec3f,
    @location(1) normal: vec3f,
    @location(2) uv: vec2f,  // base colour
    @location(3) uv2: vec2f, // free for a game's own shader
    @location(4) joints: vec4u,
    @location(5) weights: vec4f,
}
struct Instance {
    @location(6) pos: vec3f,
    @location(7) rot: vec4f,
    @location(8) scale: f32,
    @location(9) first_joint: u32,
    @location(10) inst: vec4u,
    @location(11) param: vec4f,
}

fn place(i: Instance, p: vec3f) -> vec3f {
    return i.pos + rotate(i.rot, p) * i.scale;
}

struct Posed {
    pos: vec3f,
    normal: vec3f,
}

// A vertex moved from the bind pose to this frame's pose, still in model space.
fn skin(v: Vertex, i: Instance) -> Posed {
    if draw.skinned == 0u {
        return Posed(v.pos, v.normal);
    }
    var rows = array<vec4f, 3>();
    for (var k = 0; k < 4; k++) {
        let at = (i.first_joint + v.joints[k]) * 3u;
        for (var r = 0u; r < 3u; r++) {
            rows[r] += joint_rows[at + r] * v.weights[k];
        }
    }
    let p = vec4f(v.pos, 1.0);
    let n = v.normal;
    return Posed(
        vec3f(dot(rows[0], p), dot(rows[1], p), dot(rows[2], p)),
        normalize(vec3f(dot(rows[0].xyz, n), dot(rows[1].xyz, n), dot(rows[2].xyz, n))),
    );
}
