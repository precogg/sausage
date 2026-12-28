// One hexagonal column per instance, thrown up and heated as the wave passes.
#include "wave"
#include "column_io"

struct Vertex {
    @location(0) at: vec3f,     // y: 0 foot, 1 top
    @location(1) normal: vec3f,
    @location(2) rim: f32,      // 1 at the edge of the top face
    @location(3) column: vec4f, // x, z, resting height, shade
}

@vertex fn main(v: Vertex) -> Column {
    let wave = disturb(v.column.xy);
    let top = v.column.z + wave.x;
    let world = vec3f(v.at.x + v.column.x, mix(-4.0, top, v.at.y), v.at.z + v.column.y);
    let fade = saturate(1.15 - length(v.column.xy) / 15.0);
    return Column(v.normal, v.rim, wave.y, v.column.w, top - world.y, fade, project(world));
}
