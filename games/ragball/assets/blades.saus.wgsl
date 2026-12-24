#include "surface"
#include "pitch"

// Use the upper face's light on both sides of a blade.
@fragment fn main(s: Surface) -> @location(0) vec4f {
    let stripe = mix(vec3f(0.050, 0.185, 0.045), vec3f(0.070, 0.245, 0.060), s.extra_1.x);
    let own = stripe * mix(vec3f(0.54, 0.64, 0.55), vec3f(1.95, 1.58, 1.16), s.extra_0.x);
    let n = normalize(s.normal);
    let lit = stylised_light(own, n, normalize(frame.eye.xyz - s.world), 0.0, sun_visible(s.world, n));
    return vec4f(lit + goal_wave(s.world.xz, frame.game[1].x, frame.game[1].y), 1.0);
}
