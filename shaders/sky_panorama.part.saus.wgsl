// A picture of all directions, twice as wide as high. The middle column is toward -Z, and the top row is straight up.
fn panorama_uv(dir: vec3f) -> vec2f {
    return vec2f(0.5 + atan2(dir.x, -dir.z) / 6.2831853, acos(clamp(dir.y, -1.0, 1.0)) / 3.14159265);
}

fn panorama_dir(uv: vec2f) -> vec3f {
    let turn = (uv.x - 0.5) * 6.2831853;
    let down = uv.y * 3.14159265;
    return vec3f(sin(turn) * sin(down), cos(down), -cos(turn) * sin(down));
}

// The sampler repeats from side to side. From top to bottom it must not: the ground would show at the zenith.
fn panorama_inside(uv: vec2f, half_texel: f32) -> vec2f {
    return vec2f(uv.x, clamp(uv.y, half_texel, 1.0 - half_texel));
}
