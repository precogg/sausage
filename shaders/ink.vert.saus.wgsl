// Ink outline: an inverted hull pushed out a constant number of pixels, whatever the lens and the shape of the pane.
#include "mesh"

const DEFAULT_LENS: f32 = 0.4877; // half the height of what platform.Camera sees a metre ahead, unless its fov_deg is set

struct Out {
    @location(0) uv: vec2f,
    @location(1) light: f32,
    @builtin(position) clip: vec4f,
}

@vertex fn main(v: Vertex, i: Instance) -> Out {
    let posed = skin(v, i);
    var clip = frame.view_proj * vec4f(place(i, posed.pos), 1.0);
    // How the picture of the vertex moves, in pixels, when the vertex moves along its normal.
    let way = frame.view_proj * vec4f(rotate(i.rot, posed.normal), 0.0);
    let dir = (way.xy * clip.w - clip.xy * way.w) * frame.viewport.xy;
    let len = length(dir);
    if len > 1e-5 && clip.w > 0.0 {
        // Figures farther away get a thinner line, so that distant crowds don't turn to ink. What a long lens brings near is
        // not far away: the distance is that at which the default lens shows it as large.
        let metres = clip.w * length(frame.up.xyz) / DEFAULT_LENS;
        let width = frame.outline.x * clamp(frame.outline.y / metres, frame.outline.z, 1.0);
        clip = vec4f(clip.xy + dir / len * width * 2.0 / frame.viewport.xy * clip.w, clip.zw);
    }
    // In the dark, ink is not brighter than what it surrounds.
    let light = min(dot(frame.sun_color.rgb + frame.ambient.rgb, vec3f(0.2126, 0.7152, 0.0722)), 1.0);
    return Out(v.uv, light, clip);
}
