// A cooked mesh vertex and the platform.DrawMesh or platform.KeptMesh it is drawn with, laid out in packages/render/src/pipelines.blood.
#include "frame"

// What a draw call has for all of its meshes: push_draws in packages/render/src/kept.blood. Of a DrawMesh only `skinned` is not 0.
struct Draw {
    skinned: u32,    // 0: the mesh has no joints
    row_joints: u32, // of a table of kept poses (ADR 0047); 0: first_joint names a joint of this frame's list
    once: vec2u,     // 1: the clip stays on its last row. Here and below the clip comes first, then the one before it
    add: vec4u,      // to inst
    rows: vec4u,     // the first row and how many, of both
    pace: vec4f,     // how many rows it has played, and rows a second, of both
    seconds: f32,    // since the first figures change to the clip
    delay_scale: f32,
}

@slot(1) var<uniform> draw: Draw;

// Every skinned figure's joints this frame, or a table of poses that stays, as rows of 3x4 matrices (platform.JointMatrix).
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
    @location(12) beat: vec2f, // KeptMesh.phase and delay; of a DrawMesh no number at all
}

fn place(i: Instance, p: vec3f) -> vec3f {
    return i.pos + rotate(i.rot, p) * i.scale;
}

fn row_in(first: u32, count: u32, once: u32, played: f32, phase: f32) -> u32 {
    if once != 0u {
        return first + u32(clamp(floor(played), 0.0, f32(count - 1u)));
    }
    let n = f32(count);
    let at = floor(played + phase);
    return first + min(u32(max(at - floor(at / n) * n, 0.0)), count - 1u);
}

// The first of the joints that a figure's vertices count from.
fn joints_from(i: Instance) -> u32 {
    if draw.row_joints == 0u {
        return i.first_joint;
    }
    let late = i.beat.y * draw.delay_scale;
    var row = 0u;
    if draw.seconds >= late {
        row = row_in(draw.rows.x, draw.rows.y, draw.once.x, draw.pace.x - late * draw.pace.y, i.beat.x);
    } else {
        row = row_in(draw.rows.z, draw.rows.w, draw.once.y, draw.pace.z, i.beat.x);
    }
    return row * draw.row_joints + i.first_joint;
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
    let first = joints_from(i);
    var rows = array<vec4f, 3>();
    for (var k = 0; k < 4; k++) {
        let at = (first + v.joints[k]) * 3u;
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
