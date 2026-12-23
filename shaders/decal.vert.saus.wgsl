// The box of a platform.DrawDecal, seen from inside so that the camera may stand in it.
#include "vfx"

struct Decal {
    @location(0) pos: vec3f,
    @location(1) rot: vec4f,
    @location(2) half_size: vec3f,
    @location(3) uv: vec4f,
    @location(4) color: vec4f,
    @location(5) normal_fade: f32,
    @location(6) blend: u32,
}
struct Out {
    @location(0) @interpolate(flat) pos: vec3f,
    @location(1) @interpolate(flat) rot: vec4f,
    @location(2) @interpolate(flat) half_size: vec3f,
    @location(3) @interpolate(flat) uv: vec4f,
    @location(4) @interpolate(flat) color: vec4f, // linear
    @location(5) @interpolate(flat) normal_fade: f32,
    @location(6) @interpolate(flat) blend: u32,
    @builtin(position) clip: vec4f,
}

const CORNERS = array<vec2f, 6>(vec2f(-1, -1), vec2f(1, -1), vec2f(1, 1), vec2f(-1, -1), vec2f(1, 1), vec2f(-1, 1));

@vertex fn main(d: Decal, @builtin(vertex_index) id: u32) -> Out {
    let face = id / 6u;
    let axis = face >> 1u;
    let side = select(-1.0, 1.0, (face & 1u) == 1u);
    // side: keep every face counter-clockwise seen from outside
    let c = CORNERS[id % 6u] * vec2f(side, 1.0);
    var p = vec3f(c.x, c.y, side);
    if axis == 0u {
        p = vec3f(side, c.x, c.y);
    } else if axis == 1u {
        p = vec3f(c.y, side, c.x);
    }
    var clip = lens.view_proj * vec4f(d.pos + rotate(d.rot, p * d.half_size), 1.0);
    // The far side of a box that reaches past the camera's range still has to cover its pixels.
    clip.z = min(clip.z, clip.w * 0.999999);
    return Out(d.pos, d.rot, d.half_size, d.uv, vec4f(to_linear(d.color.rgb), d.color.a), d.normal_fade, d.blend, clip);
}
