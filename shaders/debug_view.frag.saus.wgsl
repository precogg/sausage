// What the renderer works with, instead of the picture (platform.DebugView). Clipping is in grade.frag.saus.wgsl.
#include "pane"
#include "post"
#include "lens_read"

struct View {
    stage: Stage,
    what: vec4f, // x: platform.DebugView; y: how much of the bloom is seen
}

@slot(1) var<uniform> show: View;
@each_view @slot(1) var scene: texture_2d<f32>;
@slot(1) var scene_smp: sampler;
@each_view @slot(2) var light_map: texture_2d<f32>; // the occlusion, the bloom, or how many surfaces lie in one plane
@slot(2) var light_smp: sampler;

fn cascade_color(i: i32) -> vec3f {
    switch i {
        case 0: { return vec3f(1.0, 0.35, 0.3); }
        case 1: { return vec3f(0.4, 1.0, 0.35); }
        case 2: { return vec3f(0.35, 0.55, 1.0); }
        default: { return vec3f(1.0, 0.9, 0.3); }
    }
}

// The map as it is, not as a surface reads it. Its texels are 1 or 2 pixels wide; a single one means there is none.
fn occlusion_near(px: vec2i) -> vec3f {
    let size = vec2i(textureDimensions(light_map));
    if size.x == 1 {
        return vec3f(1.0);
    }
    return textureLoad(light_map, min(px / i32(max(frame.shadow_map.w, 1.0)), size - 1), 0).rgb;
}

fn fights_at(at: vec2i, size: vec2i) -> bool { return textureLoad(light_map, clamp(at, vec2i(0), size - 1), 0).r > 1.5; }

// Whether surfaces fight over the pixel and its neighbours: over all of a square of two by two. Where only edges cross, as those of
// grass do, single pixels have two things as near, and those are no fight. The map may be smaller than the picture.
fn fought(uv: vec2f) -> bool {
    let size = vec2i(textureDimensions(light_map));
    let at = vec2i(uv * vec2f(size));
    for (var i = 0; i < 4; i++) {
        let first = at - vec2i(i & 1, i >> 1);
        if fights_at(first, size) && fights_at(first + vec2i(1, 0), size) && fights_at(first + vec2i(0, 1), size) && fights_at(first + 1, size) {
            return true;
        }
    }
    return false;
}

fn seen(px: vec2i) -> vec3f {
    let depth = depth_at(px);
    let uv = (vec2f(px) + 0.5) / vec2f(textureDimensions(scene));
    switch i32(show.what.x) {
        case 1: {
            // White up to a metre, and a step darker each time it is twice as far.
            let away = log2(max(metres_of(depth), 1.0)) / log2(max(frame.ahead.w, 2.0));
            return vec3f(select(0.0, saturate(1.0 - away), depth > 0.0));
        }
        case 2: {
            if depth <= 0.0 {
                return vec3f(0.0);
            }
            return normal_of(px, world_of(px)) * 0.5 + 0.5;
        }
        case 3: { return occlusion_near(px).rrr; }
        case 4: { return occlusion_near(px).ggg; }
        case 5: {
            let lit = to_srgb(saturate(vec3f(luma_of(textureSampleLevel(scene, scene_smp, uv, 0.0).rgb))));
            if depth <= 0.0 || frame.shadow.x < 0.5 {
                return lit;
            }
            if frame.cascade_ends.w == 0.0 {
                // One map around what the camera looks at.
                let p = frame.cascades[0] * vec4f(world_of(px), 1.0);
                return lit * select(vec3f(1.0), cascade_color(0), all(p.xy >= vec2f(0.0)) && all(p.xy <= vec2f(1.0)) && p.z <= 1.0);
            }
            for (var i = 0; i < i32(frame.shadow.x + 0.5); i++) {
                if metres_of(depth) < frame.cascade_ends[i] {
                    return lit * cascade_color(i);
                }
            }
            return lit;
        }
        case 9: {
            // The picture in grey, and what fights in a color that hardly any game has.
            if fought(uv) {
                return vec3f(1.0, 0.0, 0.85);
            }
            return to_srgb(saturate(vec3f(luma_of(textureSampleLevel(scene, scene_smp, uv, 0.0).rgb)))) * 0.6;
        }
        default: {
            let pane = vec4f(frame.viewport.zw, frame.viewport.xy);
            let glow_uv = lens_uv(vec2f(px) + 0.5, pane, vec2f(textureDimensions(light_map)), vec2f(textureDimensions(scene)));
            return to_srgb(saturate(textureSampleLevel(light_map, light_smp, glow_uv, 0.0).rgb * show.what.y));
        }
    }
}

#include "screen_in"

@fragment fn main(screen: ScreenIn) -> @location(0) vec4f {
    let at = screen.at;
    let px = clamp(at.xy * show.stage.step.xy, show.stage.area.xy, show.stage.area.zw);
    var alpha = 1.0;
    if show.stage.step.w > 0.0 { alpha = textureLoad(scene, vec2i(px), 0).a; }
    return finished(show.stage, seen(vec2i(px)) * alpha, at.xy, alpha);
}
