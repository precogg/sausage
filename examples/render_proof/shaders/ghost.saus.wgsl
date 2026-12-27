// Light around the edges and thin in the middle: p0 to p2 are the color, p3 how opaque the middle is, p4 the edges, and
// p5 how sharp they are.
#include "surface"

@fragment fn main(s: Surface) -> @location(0) vec4f {
    let edge = pow(1.0 - saturate(dot(seen_normal(s), normalize(frame.eye.xyz - s.world))), max(material.q.y, 0.1));
    return vec4f(light(s, material.p.rgb, 0.8) + material.p.rgb * edge, mix(material.p.w, material.q.x, edge));
}
