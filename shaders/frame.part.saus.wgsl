// Pushed once per pass to uniform slot 0 of both stages. push_view in packages/render/src/view.blood writes it, field for field.
// It is what a surface shader may read of the frame (ADR 0045). Only view_proj changes for shadow passes. What has @each_view is another
// for each eye of a headset: a pass that draws both has two of each, and reads that of its eye (ADR 0121).
#include "common"

struct Lamp {
    place: vec4f,  // xyz: where; w: radius (m)
    color: vec4f,  // rgb: linear, times energy; w: the cosine from which on the cone is full
    toward: vec4f, // xyz: where a spotlight points; w: the cosine of its edge, below -1 when it shines all around
    shape: vec4f,  // x: the power of the distance by which it falls; y: how strongly it gleams; z: its place among the shadow maps, or 0:
                   // from 1 on with six faces, from -1 down with one map; w: how much of its light a shadow takes
}

struct Frame {
    @each_view view_proj: mat4x4f,
    @each_view eye: vec4f,       // xyz: camera position; w: near plane (m)
    viewport: vec4f,  // xy: size of the pane in px; zw: where it begins
    sun_dir: vec4f,   // xyz: toward the sun
    sun_color: vec4f, // rgb: linear, times energy; w: how many cascades have a soft edge, from the first on
    ambient: vec4f,   // rgb: linear, times energy; w: how much of the ambient light is the sky's instead
    sky: vec4f,       // rgb: linear background, faintly reflected by every surface
    @each_view ahead: vec4f,     // xyz: where the camera looks, of length 1; w: far plane (m)
    @each_view right: vec4f,     // xyz: at one metre ahead, from the middle of the pane to its right edge; w: how far the middle is from
                                 // where the camera looks, in these: 0 but for an eye of a headset
    @each_view up: vec4f,        // the same, to its top edge
    time: vec4f,      // x: Environment.seconds; yz: in a post effect at half size, how large the scene is that it reads, px; else 0
    game: array<vec4f, 16>, // Environment.game_0..15
    // The sun's shadow map: a square of 1, 2x1 or 2x2 tiles, one for each cascade.
    cascades: array<mat4x4f, 4>, // from the world to uv and depth in the whole map
    cascade_ends: vec4f,         // metres ahead of the camera
    cascade_texels: vec4f,       // metres to a texel
    shadow: vec4f,     // x: how many cascades, 0 for no shadows; y: Shadows.blend; z: Shadows.softness; w: platform.Level
    shadow_map: vec4f, // xy: one texel in uv; z: contact shadows are on; w: occlusion is on, and how many px wide its texels are
    sky_zenith: vec4f,  // rgb; w: -1 transparent, 0 flat, 1 gradient, 2 panorama
    sky_horizon: vec4f, // rgb; w: Sky.turn_deg in radians
    sky_ground: vec4f,  // rgb; w: Sky.energy
    sky_haze: vec4f,    // rgb; w: Sky.haze_amount
    sky_more: vec4f,    // xy: the sines between which the haze thins out; z: Sky.ground_light; w: Sky.reflection
    fog_color: vec4f,   // rgb; w: Fog.amount
    fog_range: vec4f,   // x: platform.FogMode; y: begin; z: end; w: curve
    fog_height: vec4f,  // x: density; y: base; z: falloff; w: Fog.over_sky
    fog_sun: vec4f,     // rgb: times Fog.sun_glow_amount; w: 1 where solid things do their own fog, as on the Quest path
    outline: vec4f,     // x: width in px of this pane; y: full_width_to; z: thinnest
    crease: vec4f,      // x: Outlines.crease; y: width in px of this pane; z: crease_to
    lamp_count: vec4u,  // x: how many; y: how many of them have a shadow, which are the first ones
    lamps: array<Lamp, 32>,
}

@slot(0) var<uniform> frame: Frame;

// How far ahead of the camera something of that depth is. The depth is 1 at the near plane and 0 at the far one.
fn metres_of(depth: f32) -> f32 {
    return frame.eye.w * frame.ahead.w / (frame.eye.w + depth * (frame.ahead.w - frame.eye.w));
}

// From the eye through a place in the pane, 0 to 1 from its top left. It reaches one metre ahead; its length is 1 or more.
fn ray_through(uv: vec2f) -> vec3f {
    let at = uv * 2.0 - 1.0;
    return frame.ahead.xyz + frame.right.xyz * (at.x + frame.right.w) - frame.up.xyz * (at.y - frame.up.w);
}

// Where in the pane the camera looks straight ahead, from -1 to 1: its middle, but for an eye of a headset. y goes down, as pixels do.
fn straight_ahead() -> vec2f { return vec2f(-frame.right.w, frame.up.w); }

// Where in the pane a pixel of the target is, 0 to 1 from its top left.
fn pane_uv(px: vec2f) -> vec2f {
    return (px - frame.viewport.zw) / frame.viewport.xy;
}
