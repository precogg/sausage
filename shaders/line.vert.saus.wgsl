// A debug line per instance (platform.DebugLine), its ends picked by the vertex id.
#include "frame"

struct Line {
    @location(0) a: vec3f,
    @location(1) b: vec3f,
    @location(2) color: vec4f,
}
struct Out {
    @location(0) color: vec4f,
    @builtin(position) clip: vec4f,
}

@vertex fn main(l: Line, @builtin(vertex_index) id: u32) -> Out {
    let end = select(l.b, l.a, id == 0u);
    return Out(vec4f(to_linear(l.color.rgb) * l.color.a, l.color.a), frame.view_proj * vec4f(end, 1.0));
}
