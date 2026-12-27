// Cold basalt with a violet sheen, or molten: bright along the rim, running down the sides.
#include "column_io"

fn ember(h: f32) -> vec3f {
    var c = mix(vec3f(0.0), vec3f(0.32, 0.015, 0.16), smoothstep(0.02, 0.25, h));
    c = mix(c, vec3f(1.3, 0.12, 0.04), smoothstep(0.2, 0.55, h));
    return mix(c, vec3f(3.2, 1.25, 0.2), smoothstep(0.5, 0.95, h));
}

@fragment fn main(f: Column) -> @location(0) vec4f {
    let moon = saturate(dot(f.normal, normalize(vec3f(-0.55, 0.7, 0.35))));
    var c = (0.12 + 0.88 * moon) * mix(vec3f(0.018, 0.016, 0.05), vec3f(0.05, 0.045, 0.12), f.shade);
    let top = f.normal.y > 0.5;
    let edge = select(0.0, smoothstep(0.7, 0.95, f.rim), top);
    c += edge * vec3f(0.02, 0.022, 0.06);
    let flow = select(0.7 * exp(-f.below * 1.6), 0.3 + 0.7 * edge, top);
    c += ember(saturate(f.heat)) * flow;
    return vec4f(c * f.fade, 1.0);
}
