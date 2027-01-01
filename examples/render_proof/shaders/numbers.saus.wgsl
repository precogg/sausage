// Twelve strips from left to right, each as bright as the material's parameter of that number.
#include "surface"

@fragment fn main(s: Surface) -> @location(0) vec4f {
    let all = array<vec4f, 3>(material.p, material.q, material.r);
    let i = min(u32(s.uv.x * 12.0), 11u);
    return vec4f(vec3f(all[i / 4u][i % 4u]), 1.0);
}
