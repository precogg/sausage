// A platform.DrawRibbonVert; the renderer makes triangles of the strips.
#include "vfx"
#include "particle_io"

struct Span {
    how: vec2u, // as in particle_io.part.saus.wgsl
}

@slot(1) var<uniform> span: Span;

@vertex fn main(@location(0) pos: vec3f, @location(1) uv: vec2f, @location(2) color: vec4f) -> Out {
    let clip = lens.view_proj * vec4f(pos, 1.0);
    return Out(uv, vec4f(to_linear(color.rgb), color.a), clip.w, span.how, clip);
}
