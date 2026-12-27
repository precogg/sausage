// A pixel at the edge of a thing has samples of what is near and of what is far. One fog for both would leave a bright or dark
// line around everything, and an outline, which the depth to read does not have, would get the fog of what is behind it. So
// two draws share the work: `between` is their depth, and the depth test gives each the samples on its side. The sky comes
// after them, with a fog of its own, and covers what they do to its samples.
#include "pane"
#include "fog"

struct Sides {
    far: f32,     // the depth of what is behind, 0 where there is only sky
    near: f32,    // and of what is before
    between: f32, // 1 where there is only one, and the first draw does all
}

const AROUND = array<vec2f, 8>(
    vec2f(1.0, 0.0), vec2f(-1.0, 0.0), vec2f(0.0, 1.0), vec2f(0.0, -1.0), vec2f(0.7071, 0.7071), vec2f(-0.7071, 0.7071), vec2f(0.7071, -0.7071), vec2f(-0.7071, -0.7071),
);

fn depth_near(px: vec2i, away: vec2f) -> f32 {
    let first = max(vec2i(ceil(frame.viewport.zw - 0.5)), vec2i(0));
    let last = min(vec2i(ceil(frame.viewport.zw + frame.viewport.xy - 0.5)), vec2i(textureDimensions(depth_map))) - 1;
    return depth_at(clamp(px + vec2i(round(away)), first, max(first, last)));
}

// Both draws must come to the same `between`, so it is made only of what every compiler computes alike.
fn sides_at(px: vec2i) -> Sides {
    var around = AROUND;
    let here = depth_at(px);
    let wide = select(0.0, ceil(frame.outline.x) + 1.0, frame.outline.x > 0.0);
    var depths: array<f32, 16>;
    var low = 2.0;
    var high = here;
    for (var i = 0; i < 8; i++) {
        depths[i] = depth_near(px, around[i] * 1.4143);
        depths[i + 8] = here;
        if wide > 0.0 {
            depths[i + 8] = depth_near(px, around[i] * wide);
        }
        low = min(low, min(select(depths[i], 2.0, depths[i] <= 0.0), select(depths[i + 8], 2.0, depths[i + 8] <= 0.0)));
        high = max(high, max(depths[i], depths[i + 8]));
    }
    if high <= 0.0 {
        return Sides(0.0, 0.0, 1.0);
    }
    low = min(low, select(here, 2.0, here <= 0.0));
    // Hardly farther than its neighbours, it is all one.
    if high <= low * 1.02 {
        return Sides(select(high, here, here > 0.0), 0.0, 1.0);
    }
    let between = (low + high) * 0.5;
    // On either side what is nearest to the border: for ground that runs away, that is right here.
    var far = low;
    var near = high;
    for (var i = 0; i < 16; i++) {
        if depths[i] <= between {
            far = max(far, depths[i]);
        } else {
            near = min(near, depths[i]);
        }
    }
    return Sides(select(far, here, here > 0.0 && here <= between), select(near, here, here > between), between);
}

fn fog_at(px: vec2i, depth: f32) -> vec4f {
    // With no sky draw to cover the fog, empty pixels must stay clear.
    if frame.sky_zenith.w < 0.0 && depth_at(px) <= 0.0 { return vec4f(0.0); }
    return fog_to(frame.eye.xyz + ray_through(pane_uv(vec2f(px) + 0.5)) * metres_of(depth));
}

struct Fogged {
    @location(0) color: vec4f,
    @builtin(frag_depth) depth: f32,
}
