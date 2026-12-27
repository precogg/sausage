// A unit cube generated from the vertex id and placed per instance by a platform.DrawBox.
#include "frame"

struct Box {
    @location(0) pos: vec3f,
    @location(1) rot: vec4f,
    @location(2) half_size: vec3f,
    @location(3) color: vec4f,
}
struct Out {
    @location(0) @interpolate(perspective, centroid) world: vec3f,
    @location(1) normal: vec3f,
    @location(2) color: vec3f,
    @builtin(position) clip: vec4f,
}

const CORNERS = array<vec2f, 6>(vec2f(-1, -1), vec2f(1, -1), vec2f(1, 1), vec2f(-1, -1), vec2f(1, 1), vec2f(-1, 1));

@vertex fn main(b: Box, @builtin(vertex_index) id: u32) -> Out {
    let face = id / 6u;
    let axis = face >> 1u;
    let side = select(-1.0, 1.0, (face & 1u) == 1u);
    // side: keep every face counter-clockwise seen from outside
    let c = CORNERS[id % 6u] * vec2f(side, 1.0);
    let n = side * vec3f(f32(axis == 0u), f32(axis == 1u), f32(axis == 2u));
    var p = vec3f(c.x, c.y, side);
    if axis == 0u {
        p = vec3f(side, c.x, c.y);
    } else if axis == 1u {
        p = vec3f(c.y, side, c.x);
    }
    let world = b.pos + rotate(b.rot, p * b.half_size);
    return Out(world, rotate(b.rot, n), to_linear(b.color.rgb), frame.view_proj * vec4f(world, 1.0));
}
