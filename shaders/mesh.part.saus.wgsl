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
    fade: f32,       // how many seconds each takes to go over
    pass_id: u32,
    // Of the mesh (ADR 0065). How many shape keys a draw of the list gives weights for, and how many vertices the mesh has;
    // 0 for a kept set, which draws the mesh as it was cooked.
    shapes: u32,
    shape_vertices: u32,
    glows: u32,      // 1: the fourth weight of each vertex is how much it glows, and not a weight
    live: u32,       // 1: a kept set whose meshes each have a platform.KeptLive in this frame (ADR 0060)
}

@slot(1) var<uniform> draw: Draw;

// Every skinned figure's joints this frame, or a table of poses that stays, as rows of 3x4 matrices (platform.JointMatrix).
// Behind the joints of the frame are the weights of its shape keys, four in a row (ADR 0065).
@slot(0) var<storage, read> joint_rows: array<vec4f>;

// What a draw has beyond that, of which there is never more than one, as a kept mesh has no shape keys:
// - with `draw.shapes`, for each key, vertex by vertex, the move of its position and of its normal, six floats;
// - with `draw.live`, for each mesh of the kept set its platform.KeptLive, three rows of four floats: see live_move,
//   live_rot and live_param.
// For other draws another buffer stands in. It is of floats, as the moves of a mesh need not fill a last row of four.
@slot(1) var<storage, read> mesh_extra: array<f32>;

struct Vertex {
    @location(0) pos: vec3f,
    @location(1) normal: vec3f,
    @location(2) uv: vec2f,  // base colour
    @location(3) uv2: vec2f, // free for a game's own shader
    @location(4) joints: vec4u,
    @location(5) weights: vec4f,
    @location(13) color: vec4f, // linear, and white for a mesh without colors
    @builtin(vertex_index) index: u32,
}
struct Instance {
    @location(6) pos: vec3f,
    @location(7) rot: vec4f,
    @location(8) scale: vec4f, // x: scale; y, z, w: stretch_x, _y and _z (ADR 0060)
    @location(9) own: vec4u, // first_joint, tint as 0xRRGGBBAA in sRGB, and the place of a kept mesh in its set; w is not used
    @location(10) inst: vec4u,
    @location(11) param: vec4f, // without what the frame adds: see param_of
    @location(12) beat: vec2f, // KeptMesh.phase and delay; of a DrawMesh with shape keys x has where its weights begin
}

// A kept mesh's platform.KeptLive of this frame (ADR 0060). For all others nothing is moved, turned or added.
// `i.own.z` and not @builtin(instance_index), which leaves out the first instance of a draw on Direct3D 12 only.
fn live_row(i: Instance, row: u32) -> vec4f {
    let at = i.own.z * 12u + row * 4u;
    return vec4f(mesh_extra[at], mesh_extra[at + 1u], mesh_extra[at + 2u], mesh_extra[at + 3u]);
}

fn live_move(i: Instance) -> vec3f {
    if draw.live == 0u {
        return vec3f(0.0);
    }
    return live_row(i, 0u).xyz;
}

fn live_rot(i: Instance) -> vec4f {
    if draw.live == 0u {
        return vec4f(0.0, 0.0, 0.0, 1.0);
    }
    return live_row(i, 1u);
}

fn live_param(i: Instance) -> vec4f {
    if draw.live == 0u {
        return vec4f(0.0);
    }
    return live_row(i, 2u);
}

// A direction of the mesh in the world: turned as the thing stands, and then by what the frame gives it.
fn turn_both(i: Instance, v: vec3f) -> vec3f {
    let stands = rotate(i.rot, v);
    if draw.live == 0u {
        return stands;
    }
    return rotate(live_rot(i), stands);
}

// Where a point of the mesh, posed, is in the world.
fn place(i: Instance, p: vec3f) -> vec3f {
    return i.pos + live_move(i) + turn_both(i, p * i.scale.yzw) * i.scale.x;
}

// The same for a normal: a stretch along one axis makes normals lean away from it. Without one it stays as it is.
fn turn_normal(i: Instance, n: vec3f) -> vec3f {
    let s = i.scale.yzw;
    // What the inverse of the stretch does, times its determinant, which needs no division and keeps a flattened mesh lit.
    let c = vec3f(s.y * s.z, s.x * s.z, s.x * s.y);
    if all(c == vec3f(1.0)) {
        return turn_both(i, n);
    }
    let m = n * c;
    if dot(m, m) == 0.0 {
        return turn_both(i, n);
    }
    return turn_both(i, normalize(m));
}

// The color of a vertex times the tint of the thing, linear. This is the `color` that a surface gets.
fn color_of(v: Vertex, i: Instance) -> vec4f {
    let t = i.own.y;
    // Most have none, and stay what they are to the last bit.
    if t == 0xffffffffu {
        return v.color;
    }
    let c = vec4f(vec4u(t >> 24u, t >> 16u, t >> 8u, t) & vec4u(255u)) / 255.0;
    return v.color * vec4f(to_linear(c.rgb), c.a);
}

// The instance's numbers with what the frame adds to them.
fn param_of(i: Instance) -> vec4f {
    return i.param + live_param(i);
}

fn row_in(first: u32, count: u32, once: u32, played: f32, phase: f32) -> u32 {
    if once != 0u {
        return first + u32(clamp(floor(played), 0.0, f32(count - 1u)));
    }
    let n = f32(count);
    let at = floor(played + phase);
    return first + min(u32(max(at - floor(at / n) * n, 0.0)), count - 1u);
}

// Where the joints of a figure begin: in the pose it comes from and the one it goes to, and how far it has gone, 0 to 1.
struct Stance {
    old: u32,
    now: u32,
    share: f32,
}

fn stance_of(i: Instance) -> Stance {
    if draw.row_joints == 0u {
        return Stance(i.own.x, i.own.x, 1.0);
    }
    let late = i.beat.y * draw.delay_scale;
    let since = draw.seconds - late;
    var share = 0.0;
    if since >= 0.0 {
        share = 1.0;
        if since < draw.fade {
            share = since / draw.fade;
        }
    }
    let now = row_in(draw.rows.x, draw.rows.y, draw.once.x, draw.pace.x - late * draw.pace.y, i.beat.x);
    let old = row_in(draw.rows.z, draw.rows.w, draw.once.y, draw.pace.z, i.beat.x);
    return Stance(old * draw.row_joints + i.own.x, now * draw.row_joints + i.own.x, share);
}

struct Posed {
    pos: vec3f,
    normal: vec3f,
}

// How much a joint pulls a vertex. Of a mesh that glows only three do.
fn pulls(v: Vertex) -> vec4f {
    if draw.glows != 0u {
        return vec4f(v.weights.xyz, 0.0);
    }
    return v.weights;
}

// How much of its color a vertex gives off as light, 0 to 1 (ADR 0065).
fn glow_of(v: Vertex) -> f32 {
    return select(0.0, v.weights.w, draw.glows != 0u);
}

// The matrix of a vertex, as rows, in the pose whose joints begin at `first`.
fn rows_at(v: Vertex, first: u32) -> array<vec4f, 3> {
    var rows = array<vec4f, 3>();
    let w = pulls(v);
    for (var k = 0; k < 4; k++) {
        let at = (first + v.joints[k]) * 3u;
        for (var r = 0u; r < 3u; r++) {
            rows[r] += joint_rows[at + r] * w[k];
        }
    }
    return rows;
}

// A vertex as the weights of its shape keys in this frame make it, in the bind pose. Keys without weight cost nothing.
fn shaped(v: Vertex, i: Instance) -> Posed {
    if draw.shapes == 0u {
        return Posed(v.pos, v.normal);
    }
    var pos = v.pos;
    var normal = v.normal;
    let first = bitcast<u32>(i.beat.x);
    for (var k = 0u; k < draw.shapes; k++) {
        let at = first + k;
        let w = joint_rows[at / 4u][at % 4u];
        if w != 0.0 {
            let m = (k * draw.shape_vertices + v.index) * 6u;
            pos += w * vec3f(mesh_extra[m], mesh_extra[m + 1u], mesh_extra[m + 2u]);
            normal += w * vec3f(mesh_extra[m + 3u], mesh_extra[m + 4u], mesh_extra[m + 5u]);
        }
    }
    if dot(normal, normal) == 0.0 {
        normal = v.normal;
    }
    return Posed(pos, normalize(normal));
}

// A vertex moved by its shape keys and from the bind pose to this frame's pose, still in model space.
fn skin(v: Vertex, i: Instance) -> Posed {
    let own = shaped(v, i);
    if draw.skinned == 0u {
        return own;
    }
    let stance = stance_of(i);
    var rows = rows_at(v, select(stance.old, stance.now, stance.share > 0.0));
    // Only while it goes over does a figure cost two poses.
    if stance.share > 0.0 && stance.share < 1.0 {
        let old = rows_at(v, stance.old);
        for (var r = 0; r < 3; r++) {
            rows[r] = old[r] * (1.0 - stance.share) + rows[r] * stance.share;
        }
    }
    let p = vec4f(own.pos, 1.0);
    let n = own.normal;
    var turned = vec3f(dot(rows[0].xyz, n), dot(rows[1].xyz, n), dot(rows[2].xyz, n));
    // Half way between two poses that face away from each other nothing is left of it.
    if dot(turned, turned) == 0.0 {
        turned = n;
    }
    return Posed(vec3f(dot(rows[0], p), dot(rows[1], p), dot(rows[2], p)), normalize(turned));
}
