// The hero's picture in the light of the scene, with edges that glow while it has energy (param_0 in game.blood).
#include "surface"

const GLOW = vec3f(1.0, 0.75, 0.2);

@fragment fn main(s: Surface) -> @location(0) vec4f {
    let lit = light(s, textureSample(tex_0, smp_0, s.uv).rgb, 0.3);
    let edge = 1.0 - saturate(dot(normalize(s.normal), normalize(frame.eye.xyz - s.world)));
    return vec4f(lit + GLOW * edge * edge * s.param.x, 1.0);
}
