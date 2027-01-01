// What the depth before the scene says about the light, for ambient.part.saus.wgsl and lighting.part.saus.wgsl.
#include "frame"
#include "occlusion_pack"

// Red: how much ambient light arrives. Green: how much of the sun the contact shadows leave. Blue and alpha: how far away
// that was measured. One white texel where there is none, and for what is seen through.
@each_view @slot(5) var occlusion_map: texture_2d<f32>;
@slot(5) var occlusion_smp: sampler;

// x: how much of the ambient light arrives at a place of the surface, y: how much of the sun, both 0 to 1. It belongs outside
// of branches, as it asks the neighbouring pixels which way the surface goes.
fn occlusion_at(world: vec3f) -> vec2f {
    // One over the distance is even along a flat surface on the screen, so two slopes tell it for every texel around.
    let near = 1.0 / max(dot(world - frame.eye.xyz, frame.ahead.xyz), 1e-6);
    let slope = vec2f(dpdx(near), dpdy(near));
    if textureDimensions(occlusion_map).x == 1u {
        return vec2f(1.0);
    }
    let clip = frame.view_proj * vec4f(world, 1.0);
    let px = frame.viewport.zw + (clip.xy / clip.w * vec2f(0.5, -0.5) + 0.5) * frame.viewport.xy;
    // Texels of the map are 1 or 2 pixels wide, and each was measured in the first of them.
    let wide = max(frame.shadow_map.w, 1.0);
    let low = vec2i(ceil(floor(max(frame.viewport.zw, vec2f(0.0))) / wide));
    let high = min(vec2i(ceil(floor(frame.viewport.zw + frame.viewport.xy) / wide)), vec2i(textureDimensions(occlusion_map))) - 1;

    let at = (px - 0.5) / wide;
    // At full size the pixel's own texel is mostly the only one that matters.
    let own = clamp(vec2i(round(at)), low, high);
    let mine = textureLoad(occlusion_map, own, 0);
    let room = near * 0.005 + 0.25 * (abs(slope.x) + abs(slope.y));
    if wide < 1.5 && same_surface(mine, near + dot(slope, vec2f(own) + 0.5 - px), room) > 0.5 {
        return mine.xy;
    }
    // Where it shows another thing, at an edge or at half the size, gather the 2x2 neighbourhood on this surface.
    let base = floor(at);
    let f = at - base;
    var sum = vec3f(0.0);
    for (var y = 0; y <= 1; y++) {
        let wy = select(1.0 - f.y, f.y, y == 1);
        for (var x = 0; x <= 1; x++) {
            let texel = clamp(vec2i(base) + vec2i(x, y), low, high);
            let wx = select(1.0 - f.x, f.x, x == 1);
            let s = textureLoad(occlusion_map, texel, 0);
            let same = same_surface(s, near + dot(slope, vec2f(texel) * wide + 0.5 - px), room);
            sum += vec3f(s.xy, 1.0) * (wx * wy * same);
        }
    }
    if sum.z <= 1e-4 {
        return mine.xy;
    }
    return sum.xy / sum.z;
}

// The nearest texel alone, whatever it was measured on. For fine cutouts that the depth before the scene leaves out: no texel is
// their own, so occlusion_at would gather four and end with this one.
fn occlusion_near(world: vec3f) -> vec2f {
    if textureDimensions(occlusion_map).x == 1u {
        return vec2f(1.0);
    }
    let wide = max(frame.shadow_map.w, 1.0);
    let clip = frame.view_proj * vec4f(world, 1.0);
    let px = frame.viewport.zw + (clip.xy / clip.w * vec2f(0.5, -0.5) + 0.5) * frame.viewport.xy;
    let low = vec2i(ceil(floor(max(frame.viewport.zw, vec2f(0.0))) / wide));
    let high = min(vec2i(ceil(floor(frame.viewport.zw + frame.viewport.xy) / wide)), vec2i(textureDimensions(occlusion_map))) - 1;
    return textureLoad(occlusion_map, clamp(vec2i(round((px - 0.5) / wide)), low, max(high, low)), 0).xy;
}

// Whether a texel was measured where the surface would be there: 1 to 0. there and room are one over metres.
fn same_surface(texel: vec4f, there: f32, room: f32) -> f32 {
    return saturate(2.0 - abs(1.0 / unpack_metres(texel.zw) - there) / room);
}
