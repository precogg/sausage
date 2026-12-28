#include "pbr"

// Two reserved bits select an explicit finish. The renderer resolves the session
// default for plain materials, including draws with no material ID.
const FINISH: u32 = 0x6000u;
const STYLISED: u32 = 0x4000u;
const UNLIT: u32 = 0x6000u;

@fragment fn main(s: Surface) -> @location(0) vec4f {
    let chosen = material.flags & FINISH;
    let finish = select(material.default_finish, chosen, chosen != 0u);
    let factor = select(vec4f(1.0), material.r, chosen == 0x2000u);
    let base = textureSample(tex_0, smp_0, s.uv) * s.color * factor;
    var color = base.rgb;
    if finish == STYLISED {
        let n = seen_normal(s);
        let style = select(vec3f(CEL, RIM_STRENGTH, GLOSS_SPOT), vec3f(material.p.zw, material.q.x), chosen == STYLISED);
        color = stylised_finish(base.rgb, n, normalize(frame.eye.xyz - s.world), material.p.x, sun_visible(s.world, n), style.x, style.y, style.z);
    } else if chosen == 0x2000u {
        let orm = textureSample(tex_1, smp_1, s.uv).rgb;
        let normal = textureSample(tex_2, smp_2, s.uv).rgb;
        let emission = textureSample(tex_3, smp_3, s.uv).rgb;
        color = standard_light(s, base.rgb, orm, normal, material.p.zw, material.q.w) + material.q.rgb * emission;
    } else if finish != UNLIT {
        color = standard_light(s, base.rgb, vec3f(1.0), vec3f(0.0), vec2f(0.0), 0.0);
    }
    color += base.rgb * (s.glow * (1.0 + material.p.y));
    if (material.flags & MAT_ADDITIVE) != 0u {
        color = fogged_light(color, s.world);
    } else if (material.flags & MAT_TRANSPARENT) != 0u {
        color = fogged(color, s.world);
    } else {
        return vec4f(color, 1.0);
    }
    return vec4f(color, base.a);
}
