#include "surface"

@fragment fn main(s: Surface) -> @location(0) vec4f {
    let base = s.color.rgb;
    let tubes = smoothstep(0.46,0.58,max(base.r,max(base.g,base.b)));
    return vec4f(light(s,base,0.15) + base * tubes * 1.45,1.0);
}
