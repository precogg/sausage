// What the place of look_scene.blood is made of. param: a color in sRGB, and how much of it glows (above 1 is brighter than
// white). tex_0 is only for the outline. p0: shine, p1: how much of the sky it mirrors, p2: how rough that mirror is, p3: how opaque it is with MAT_TRANSPARENT.
#include "surface"

@fragment fn main(s: Surface) -> @location(0) vec4f {
    let albedo = to_linear(s.param.rgb);
    let n = seen_normal(s);
    let v = normalize(frame.eye.xyz - s.world);
    let edge = pow(1.0 - saturate(dot(n, v)), 5.0);
    var color = light(s, albedo, material.p.x) + albedo * s.param.w;
    color += sky_reflection(reflect(-v, n), material.p.z) * material.p.y * mix(0.15, 1.0, edge);
    if (material.flags & MAT_TRANSPARENT) == 0u {
        return vec4f(fogged_solid(color, s.world), 1.0);
    }
    return vec4f(fogged(color, s.world), mix(material.p.w, 1.0, edge));
}
