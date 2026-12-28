// The built-in stylised light: one soft cel terminator band and a sunlit rim that separates figures from the ground,
// plus a flat ambient.
#include "frame"
#include "shadow"
#include "ambient"
#include "occlusion"
#include "lamp"

const PI: f32 = 3.14159265;
const CEL: f32 = 0.65;             // 0 = Lambert, 1 = a single soft terminator band
const RIM_STRENGTH: f32 = 0.45;
const GLOSS_SPOT: f32 = 1.3;       // toon highlight brightness
const GLOSS_SPOT_SIZE: f32 = 0.5;  // 0..1: how large the highlight blob is

// shine: 0 for cloth and skin, up to 1 for glossy plastic. visible: what sun_visible gave for this place. It keeps the place, from
// where the lamps, the occlusion and the contact shadows are found; a shader that never asks it gets none of them.
fn stylised_light(albedo: vec3f, n: vec3f, v: vec3f, shine: f32, visible: f32) -> vec3f {
    return stylised_finish(albedo, n, v, shine, visible, CEL, RIM_STRENGTH, GLOSS_SPOT);
}

fn stylised_finish(albedo: vec3f, n: vec3f, v: vec3f, shine: f32, visible: f32, cel: f32, rim_strength: f32, gloss: f32) -> vec3f {
    let l = frame.sun_dir.xyz;
    let ndl = dot(n, l);
    let diffuse = mix(saturate(ndl), smoothstep(-0.02, 0.2, ndl), cel);
    let fresnel = pow(1.0 - saturate(dot(n, v)), 4.0);
    let rim = fresnel * smoothstep(-0.2, 0.5, ndl) * rim_strength;
    var sun = diffuse * albedo + rim * mix(albedo, vec3f(1.0), 0.4);
    if shine > 0.0 {
        // A flat blob with a crisp edge, larger than a physical highlight so it reads from far away.
        let blinn = pow(saturate(dot(n, normalize(l + v))), mix(80.0, 10.0, GLOSS_SPOT_SIZE));
        sun += PI * smoothstep(0.45, 0.55, blinn) * smoothstep(0.0, 0.1, ndl) * shine * gloss;
    }
    // The sky's faint reflection on a rough surface. It lifts shadows toward the sky's colour. A glossy one mirrors a sky that
    // has something to see.
    let grazing = 1.0 - saturate(dot(n, v));
    var mirrored = 0.021 + 0.045 * pow(grazing, 3.0);
    if frame.sky_zenith.w > 0.0 {
        mirrored = mix(mirrored, 0.05 + 0.75 * pow(grazing, 5.0), saturate(shine));
    }
    let sheen = sky_reflection(reflect(-v, n), 1.0 - 0.8 * saturate(shine)) * mirrored;
    let arrives = select(vec2f(1.0), occlusion_at(lit_world.xyz), lit_world.w > 0.0);
    return sun * frame.sun_color.rgb * visible * arrives.y + (albedo * ambient_light(n) + sheen) * arrives.x + albedo * lamp_light(lit_world.xyz, n) * lit_world.w;
}
