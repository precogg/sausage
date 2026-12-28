// The colors of the sky that need no picture, for sky.frag, sky_panorama.frag and ambient.part.
#include "frame"

const SKY_GRADIENT: f32 = 1.0; // platform.SkyKind
const SKY_PANORAMA: f32 = 2.0;

// From a direction in the world to one in the sky, which Sky.turn_deg has turned about the up axis.
fn sky_turned(dir: vec3f) -> vec3f {
    let s = sin(frame.sky_horizon.w);
    let c = cos(frame.sky_horizon.w);
    return vec3f(dir.x * c - dir.z * s, dir.y, dir.x * s + dir.z * c);
}

// How much of the zenith and of the ground is seen at a height, the sine of the elevation. The rest is the horizon. Both
// start flat, so that the horizon is no crease.
fn gradient_parts(y: f32) -> vec2f {
    let q = pow(max(y, 0.0), 0.6);
    return vec2f(q * q * (3.0 - 2.0 * q), smoothstep(0.0, 0.2, -y));
}

fn gradient_color(y: f32) -> vec3f {
    let part = gradient_parts(y);
    return frame.sky_horizon.rgb * (1.0 - part.x - part.y) + frame.sky_zenith.rgb * part.x + frame.sky_ground.rgb * part.y;
}

// What gradient_color sends to a matte surface whose normal has this y, with `below` of the light from under the horizon.
// The curves are fits to the integral over the half sphere, right to 0.005. Each half as a whole is exact.
fn gradient_light(y: f32, below: f32) -> vec3f {
    let up = 0.5 + 0.5 * y;
    let down = 0.5 - 0.5 * y;
    let zenith = clamp(0.2899 + y * (0.4112 + y * (0.0803 + y * y * 0.0408)), 0.0, up);
    let ground = clamp(0.4379 + y * (-0.4940 + y * (0.0104 + y * y * 0.0453)), 0.0, down);
    return frame.sky_horizon.rgb * (up - zenith + below * (down - ground)) + frame.sky_zenith.rgb * zenith + frame.sky_ground.rgb * ground * below;
}

// Haze has the color it is given, whatever the energy of the sky: it has to meet the fog.
fn sky_hazed(color: vec3f, y: f32, share: f32) -> vec3f {
    let haze = frame.sky_haze.w * (1.0 - smoothstep(frame.sky_more.x, frame.sky_more.y, y));
    return mix(color, frame.sky_haze.rgb, haze * share);
}
