// A curtain of light standing on the wave's front: a ring made from the vertex id alone.
#include "wave"

struct Out {
    @location(0) @interpolate(perspective, centroid) at: vec2f, // x: around, y: up
    @location(1) @interpolate(perspective, centroid) strength: f32,
    @builtin(position) clip: vec4f,
}

const SEGMENTS: f32 = 128.0;

@vertex fn main(@builtin(vertex_index) id: u32) -> Out {
    let corner = id % 6u;
    let right = corner == 1u || corner == 2u || corner == 4u;
    let top = corner == 2u || corner == 4u || corner == 5u;
    let at = vec2f(f32(id / 6u + u32(right)) / SEGMENTS, f32(top));
    let pulse = latest_pulse();
    let radius = (scene.forward.w - pulse * PERIOD) * SPEED;
    let turn = at.x * 6.2831853;
    let ground = origin(pulse) + radius * vec2f(cos(turn), sin(turn));
    let strength = smoothstep(0.0, 1.5, radius) * (1.0 - smoothstep(9.0, 14.0, radius));
    return Out(at, strength, project(vec3f(ground.x, mix(-0.5, 3.4, at.y), ground.y)));
}
