// What depth alone says about a pixel of the scene, for passes that fill the pane.
#include "frame"

@each_view @slot(0) var depth_map: texture_depth_2d;

fn depth_at(px: vec2i) -> f32 { return textureLoad(depth_map, px, 0); }

// Where in the world the pixel's surface is.
fn world_of(px: vec2i) -> vec3f {
    return frame.eye.xyz + ray_through(pane_uv(vec2f(px) + 0.5)) * metres_of(depth_at(px));
}

// Of the two neighbours on an axis, the nearer one is on the same surface. Outside of the pane there is none.
fn slope_of(here: vec3f, px: vec2i, to: vec2i) -> vec3f {
    if any(vec2f(px + to) >= frame.viewport.zw + frame.viewport.xy) {
        return here - world_of(px - to);
    }
    if any(vec2f(px - to) < max(frame.viewport.zw, vec2f(0.0))) {
        return world_of(px + to) - here;
    }
    let on = world_of(px + to) - here;
    let back = here - world_of(px - to);
    return select(back, on, dot(on, on) < dot(back, back));
}

fn normal_of(px: vec2i, here: vec3f) -> vec3f {
    return normalize(cross(slope_of(here, px, vec2i(0, 1)), slope_of(here, px, vec2i(1, 0))));
}
