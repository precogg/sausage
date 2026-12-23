// Ink outline: an inverted hull pushed out a constant number of pixels.
#include "mesh"

const WIDTH_PX: f32 = 1.5;
// Figures further than this (m) get a thinner line, so distant crowds don't turn to ink.
const FULL_WIDTH_DISTANCE: f32 = 45.0;

struct Out {
    @location(0) uv: vec2f,
    @builtin(position) clip: vec4f,
}

@vertex fn main(v: Vertex, i: Instance) -> Out {
    let posed = skin(v, i);
    var clip = frame.view_proj * vec4f(place(i, posed.pos), 1.0);
    let dir = (frame.view_proj * vec4f(rotate(i.rot, posed.normal), 0.0)).xy;
    let len = length(dir);
    if len > 1e-5 {
        let width = WIDTH_PX * clamp(FULL_WIDTH_DISTANCE / clip.w, 0.4, 1.0);
        clip = vec4f(clip.xy + dir / len * width * 2.0 / frame.viewport.xy * clip.w, clip.zw);
    }
    return Out(v.uv, clip);
}
