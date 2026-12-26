// The panel UV runs once along each edge. glTF's V starts at the rolled
// lip. Keep the thread and the pebble grain below the distance alias limit.
#include "surface"

@fragment fn main(s: Surface) -> @location(0) vec4f {
    let n = normalize(s.normal);
    let eye = normalize(frame.eye.xyz - s.world);
    let rim = 1.0 - saturate(dot(n, eye));
    let t = s.uv.y;
    let px = fwidth(t);
    let stitch = vec2f((fract(s.uv.x * 10.0) - 0.5) * 2.65, (t - 0.065) * 78.0);
    let thread = (1.0 - smoothstep(0.45, 1.0, length(stitch))) * (1.0 - smoothstep(0.007, 0.025, px));
    let grain = sin(427.0*t + sin(s.uv.x*62.832))*sin(s.uv.x*314.159);
    let detail = 1.0 - smoothstep(0.003, 0.008, px);
    let dye = s.color.rgb * (0.84 + 0.048 * grain * detail);
    let leather = mix(dye, vec3f(0.16, 0.084, 0.039), thread * 0.68);
    return vec4f(light(s, leather, 0.17) + vec3f(0.06,0.085,0.105)*rim*rim, 1.0);
}
