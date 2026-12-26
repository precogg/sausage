// Ink outline: an inverted hull pushed out a constant number of pixels, whatever the lens and the shape of the pane.
#include "mesh"

#include "hull"

struct Out {
    @location(0) uv: vec2f,
    @location(1) light: f32,
    @location(2) color: vec3f,
    @builtin(position) clip: vec4f,
}

@vertex fn main(v: Vertex, i: Instance) -> Out {
    let posed = skin(v, i);
    let clip = frame.view_proj * vec4f(place(i, posed.pos), 1.0);
    return Out(v.uv, hull_light(), color_of(v, i).rgb, hull_clip(clip, turn_normal(i, posed.normal)));
}
