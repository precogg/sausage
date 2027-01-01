// Four bands from the bottom up, one for each texture, all with the same uv: p0 times across.
#include "surface"

@fragment fn main(s: Surface) -> @location(0) vec4f {
    let uv = vec2f(s.uv.x * material.p.x, 0.5);
    let all = array<vec4f, 4>(textureSample(tex_0, smp_0, uv), textureSample(tex_1, smp_1, uv), textureSample(tex_2, smp_2, uv), textureSample(tex_3, smp_3, uv));
    return vec4f(all[min(u32(s.uv.y * 4.0), 3u)].rgb, 1.0);
}
