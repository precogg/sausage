// One color for each thing drawn: param_0..2 are its red, green and blue as in a paint program, and param_3 how much it
// shines by itself, for flames. tex_0 is laid over it.
#include "surface"

@fragment fn main(s: Surface) -> @location(0) vec4f {
    let own = s.color.rgb * pow(saturate(s.param.rgb), vec3f(2.2)) * textureSample(tex_0, smp_0, s.uv).rgb;
    let rim = 1.0 - saturate(dot(normalize(s.normal), normalize(frame.eye.xyz - s.world)));
    let lit = light(s, own, 0.25) + own * rim * rim * 0.4;
    return vec4f(mix(lit, own * (2.2 - rim), saturate(s.param.w)), 1.0);
}
