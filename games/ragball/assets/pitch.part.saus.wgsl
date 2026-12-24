const HALF: vec2f = vec2f(19.0, 11.0);
const GOAL: f32 = 3.4;

// Metres to the nearest line of the pitch.
fn lines(p: vec2f) -> f32 {
    let q = abs(p);
    var d = abs(p.x);
    d = min(d, abs(length(p) - 3.5));
    d = min(d, abs(q.x - (HALF.x - 0.05)));
    d = min(d, max(length(p) - 0.12, 0.0));
    let box = vec2f(HALF.x - 5.0, GOAL + 1.5);
    if q.y < box.y { d = min(d, abs(q.x - box.x)); }
    if q.x > box.x { d = min(d, abs(q.y - box.y)); }
    let arc = length(vec2f(q.x - (HALF.x - 5.0), q.y)) - 2.0;
    if q.x < box.x { d = min(d, abs(arc)); }
    return d;
}

fn goal_wave(p: vec2f, seconds: f32, goal_x: f32) -> vec3f {
    if seconds < 0.0 || seconds >= 2.0 { return vec3f(0.0); }
    let at = length(p - vec2f(goal_x, 0.0)) - seconds * 24.0;
    return vec3f(1.0, 0.72, 0.30) * exp(-at * at * 0.35) * (1.0 - seconds * 0.5) * 0.8;
}
