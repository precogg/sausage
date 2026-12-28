// A quad for each platform.DrawParticle that faces the camera, or lies along its velocity as the camera sees it.
#include "vfx"
#include "particle_io"

struct Particle {
    @location(0) place: vec4f,  // xyz, and how wide it is
    @location(1) motion: vec4f, // velocity, and the turn in radians
    @location(2) color: vec4f,
    @location(3) uv: vec4f,
    @location(4) blend: u32,
    @location(5) flags: u32,
}

const STRETCHED = 1u;
const SOFT_DEPTH = 2u;
// A stretched one is as long as the way it goes in this many seconds, and never shorter than wide, nor longer than MOST widths.
const STREAK_SECONDS: f32 = 0.05;
const MOST: f32 = 12.0;

const CORNERS = array<vec2f, 6>(vec2f(0, 0), vec2f(1, 0), vec2f(1, 1), vec2f(0, 0), vec2f(1, 1), vec2f(0, 1));

@vertex fn main(p: Particle, @builtin(vertex_index) id: u32) -> Out {
    let corner = CORNERS[id];
    var c = (corner - 0.5) * vec2f(1.0, -1.0);
    var x = normalize(lens.right.xyz);
    var y = normalize(lens.up.xyz);
    let size = p.place.w;
    var length_m = size;
    let to_eye = lens.eye.xyz - p.place.xyz;
    let across = cross(p.motion.xyz, to_eye);
    if (p.flags & STRETCHED) != 0u && dot(across, across) > 1e-10 * dot(to_eye, to_eye) {
        // The top of the picture goes first.
        x = normalize(across);
        y = normalize(cross(to_eye, x));
        length_m = clamp(dot(p.motion.xyz, y) * STREAK_SECONDS, size, size * MOST);
    } else {
        let s = sin(p.motion.w);
        let k = cos(p.motion.w);
        c = vec2f(c.x * k - c.y * s, c.x * s + c.y * k);
    }
    let clip = lens.view_proj * vec4f(p.place.xyz + x * c.x * size + y * c.y * length_m, 1.0);
    return Out(mix(p.uv.xy, p.uv.zw, corner), vec4f(to_linear(p.color.rgb), p.color.a), clip.w, vec2u(p.blend, p.flags & SOFT_DEPTH), clip);
}
