// Include this in a post effect, a fragment shader over one pane of the scene before any other post processing, and write
//
//     @fragment fn main(screen: ScreenIn) -> @location(0) vec4f {
//         let uv = pane_uv(screen.at.xy);
//         return scene_at(uv);
//     }
//
// The result replaces the scene's light there: linear, before exposure and tone mapping, and it may be above 1. Keep the alpha of
// the scene. A file x.saus.wgsl in a game's assets/ is cooked by itself, and including this part is what makes it a post effect.
// Hand what platform.Assets.read gives to platform.Render.add_post_fx, and call set_frame_post_fx in each frame (ADR 0117).
//
// Of your own it may have up to 4 textures, in slots 2 to 5, and one block of up to 16 vec4f:
//
//     @slot(2) var grain: texture_2d<f32>;
//     @slot(2) var grain_sampler: sampler;
//     struct Params { edge: vec4f, tint: vec4f }
//     @slot(1) var<uniform> params: Params;
//
// All of a uv here is 0 to 1 from the top left of the pane. `screen.uv` is not: it spans the picture with all panes in it. The
// functions stay inside of the pane; a textureLoad of your own may reach into the next one.
#include "frame"
#include "screen_in"

@each_view @slot(0) var scene_color: texture_2d<f32>;
@slot(0) var scene_sampler: sampler;
// One sample per pixel, also where the color is made of several: along an edge the two do not quite agree. It has no sampler.
@each_view @slot(1) var scene_depth: texture_depth_2d;

// The size of the pane, in pixels of the scene.
fn pane_size() -> vec2f { return frame.viewport.xy; }

// The middle of the pixel nearest to `uv` or `uv` itself, no nearer to the pane's edge than the middle of its last pixel.
fn pane_px(uv: vec2f) -> vec2f {
    let first = ceil(frame.viewport.zw - 0.5) + 0.5;
    let last = ceil(frame.viewport.zw + frame.viewport.xy - 0.5) - 0.5;
    return clamp(frame.viewport.zw + uv * frame.viewport.xy, first, max(first, last));
}

// The scene's light, smooth between pixels.
fn scene_at(uv: vec2f) -> vec4f {
    return textureSampleLevel(scene_color, scene_sampler, pane_px(uv) / vec2f(textureDimensions(scene_color)), 0.0);
}

// That of one pixel.
fn scene_pixel(uv: vec2f) -> vec4f { return textureLoad(scene_color, vec2i(pane_px(uv)), 0); }

// Of one pixel: 1 at the near plane, 0 where nothing was drawn.
fn depth_at(uv: vec2f) -> f32 { return textureLoad(scene_depth, vec2i(pane_px(uv)), 0); }

// How far ahead of the camera what is seen there is: the far plane where nothing was drawn.
fn metres_at(uv: vec2f) -> f32 { return metres_of(depth_at(uv)); }

// Where in the world what is seen there is.
fn world_at(uv: vec2f) -> vec3f { return frame.eye.xyz + ray_through(uv) * metres_at(uv); }
