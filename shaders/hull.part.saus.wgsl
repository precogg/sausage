#include "fog"

const DEFAULT_LENS: f32 = 0.4877; // half the height of what platform.Camera sees a metre ahead, unless its fov_deg is set

fn hull_clip(position: vec4f, normal: vec3f) -> vec4f {
    var clip = position;
    // How the picture of the vertex moves, in pixels, when the vertex moves along its normal.
    let way = frame.view_proj * vec4f(normal, 0.0);
    let dir = (way.xy * clip.w - clip.xy * way.w) * frame.viewport.xy;
    let len = length(dir);
    if len > 1e-5 && clip.w > 0.0 {
        // Figures farther away get a thinner line, so that distant crowds don't turn to ink. What a long lens brings near is
        // not far away: the distance is that at which the default lens shows it as large.
        let metres = clip.w * length(frame.up.xyz) / DEFAULT_LENS;
        let width = frame.outline.x * clamp(frame.outline.y / metres, frame.outline.z, 1.0);
        clip = vec4f(clip.xy + dir / len * width * 2.0 / frame.viewport.xy * clip.w, clip.zw);
    }
    return clip;
}

// The fog over the ink where solid things do their own: what it adds, and how much of the ink it takes.
fn hull_fog(world: vec3f) -> vec4f {
    if frame.fog_sun.w == 0.0 { return vec4f(0.0); }
    let fog = fog_to(world);
    return vec4f(fog.rgb * fog.a, fog.a);
}

fn hull_light() -> f32 {
    // In the dark, ink is not brighter than what it surrounds.
    return min(dot(frame.sun_color.rgb + frame.ambient.rgb, vec3f(0.2126, 0.7152, 0.0722)), 1.0);
}
