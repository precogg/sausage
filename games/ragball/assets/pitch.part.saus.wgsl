const HALF: vec2f = vec2f(19.0, 11.0);
const GOAL: f32 = 3.4;

fn goal_wave(p: vec2f, seconds: f32, goal_x: f32) -> vec3f {
    if seconds < 0.0 || seconds >= 2.0 { return vec3f(0.0); }
    let at = length(p - vec2f(goal_x, 0.0)) - seconds * 24.0;
    return vec3f(1.0, 0.72, 0.30) * exp(-at * at * 0.35) * (1.0 - seconds * 0.5) * 0.8;
}

// Meadow shares its cut, stripes and chalk clearance between the grass and ground.
fn meadow_stripe(p: vec2f) -> f32 {
    let mowing = sin(p.x * 3.14159 / 1.9);
    let cross_cut = cos(p.y * 3.14159 / 2.2);
    return 0.76 * smoothstep(-0.06, 0.06, mowing) + 0.24 * smoothstep(-0.1, 0.1, cross_cut);
}

fn meadow_green(stripe: f32) -> vec3f {
    return mix(vec3f(0.014, 0.119, 0.057), vec3f(0.044, 0.204, 0.066), stripe);
}

// An inset mowing strip that runs around the banked corners.
fn verge(p: vec2f) -> f32 {
    let v = abs(p) - (HALF - 2.7);
    return length(max(v, vec2f(0.0))) + min(max(v.x, v.y), 0.0) - 1.9;
}

fn meadow_box(p: vec2f) -> vec2f {
    return abs(p) - vec2f(HALF.x - 5.0, GOAL + 1.5);
}

fn field_lines(p: vec2f) -> f32 {
    let q = abs(p);
    let circle = 3.5;
    let box = meadow_box(p);
    let corner = vec2f(-box.x, box.y);
    let penalty = length(max(corner, vec2f(0.0))) + min(max(corner.x, corner.y), 0.0);
    let arc = max(abs(length(vec2f(box.x, q.y)) - 2.0), box.x);
    // Turn the sideline into each post, clear of the goal mouth.
    let rail = verge(p);
    let border = min(max(abs(rail), GOAL - q.y), max(abs(q.y - GOAL), -rail));
    let half_way = max(q.x, circle - q.y);
    return min(min(abs(penalty), arc), min(border, min(half_way, abs(length(p) - circle))));
}
