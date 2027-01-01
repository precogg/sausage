// The fog of platform.Fog. Solid things get it from fog.frag.saus.wgsl, or on the Quest path from fogged_solid. What is seen through
// calls fogged or fogged_light.
#include "frame"

const FOG_DISTANCE: f32 = 1.0; // platform.FogMode
const FOG_HEIGHT: f32 = 2.0;

// How much of the light from so far away in a direction gets lost. dir has length 1.
fn fog_share(dir: vec3f, metres: f32) -> f32 {
    if frame.fog_range.x == FOG_DISTANCE {
        // Its slope is 0 where it begins, which leaves no line on the ground.
        return frame.fog_color.w * pow(smoothstep(frame.fog_range.y, frame.fog_range.z, metres), frame.fog_range.w);
    }
    if frame.fog_range.x == FOG_HEIGHT {
        // The density is an exponential of the height, so its sum along the way has a formula. From the lower end on nothing
        // grows, and a level way needs no division by its rise. Far below the base the fog is thick enough.
        let start = (frame.eye.y - frame.fog_height.y) / frame.fog_height.z;
        let to = start + dir.y * metres / frame.fog_height.z;
        let rise = abs(to - start);
        let mean = select((1.0 - exp(-rise)) / max(rise, 1e-3), 1.0 - 0.5 * rise, rise < 1e-3);
        return frame.fog_color.w * (1.0 - exp(-frame.fog_height.x * exp(-max(min(start, to), -60.0)) * metres * mean));
    }
    return 0.0;
}

// The fog's own color, with the sun's light in it.
fn fog_glow(dir: vec3f) -> vec3f {
    return frame.fog_color.rgb + frame.fog_sun.rgb * pow(saturate(dot(dir, frame.sun_dir.xyz)), 8.0);
}

// The fog between the eye and a place: its color, and how much of it there is.
fn fog_to(world: vec3f) -> vec4f {
    let way = world - frame.eye.xyz;
    let metres = max(length(way), 1e-4);
    return vec4f(fog_glow(way / metres), fog_share(way / metres, metres));
}

// For the sky's shaders. It is as far as anything can be.
fn sky_fogged(color: vec3f, dir: vec3f) -> vec3f {
    if frame.fog_range.x == 0.0 || frame.fog_height.w <= 0.0 {
        return color;
    }
    let metres = select(frame.ahead.w, max(frame.ahead.w, frame.fog_range.z), frame.fog_range.x == FOG_DISTANCE);
    return mix(color, fog_glow(dir), frame.fog_height.w * fog_share(dir, metres));
}

fn fogged(color: vec3f, world: vec3f) -> vec3f {
    let f = fog_to(world);
    return mix(color, f.rgb, f.a);
}

// For what is solid. On the Quest path (platform.RenderPath) no pass lays fog over the scene, as it would have to read depth in the
// middle of it, so each thing does it for itself. Everywhere else this is the color as it was.
fn fogged_solid(color: vec3f, world: vec3f) -> vec3f {
    if frame.fog_sun.w == 0.0 { return color; }
    return fogged(color, world);
}

// For MAT_ADDITIVE: light that is added gets less in fog, and never takes its color.
fn fogged_light(color: vec3f, world: vec3f) -> vec3f {
    return color * (1.0 - fog_to(world).a);
}
