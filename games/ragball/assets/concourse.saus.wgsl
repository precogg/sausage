// A worn staggered paver walk around the ground. Vary each course
// and fade its mortar lines before a brick shrinks to a pixel.
#include "surface"

@fragment fn main(s: Surface) -> @location(0) vec4f {
    let p = s.world.xz;
    let q = abs(p);
    let d = max(q.x-19.0,q.y-11.0);
    let tile = p * vec2f(1.4,2.8);
    let st = tile + vec2f(0.5 * (floor(tile.y) % 2.0),0.0);
    let id = floor(st);
    let seed = fract(sin(dot(id,vec2f(59.17,132.7)))*14589.2);
    let seam = abs(fract(st)-0.5);
    let mortar = smoothstep(0.438,0.5,max(seam.x,seam.y)) * (1.0-smoothstep(0.05,0.5,fwidth(st.y)));
    let border = 1.0 - smoothstep(0.065,0.09,abs(d-4.23));
    var color = vec3f(0.067,0.173,0.091);
    var path = vec3f(0.37,0.252,0.16);
    if s.param.x > 1.5 {
        color = vec3f(0.58,0.74,0.9);
        path = vec3f(0.28,0.415,0.55);
    } else if s.param.x > 0.5 {
        color = vec3f(0.018,0.014,0.052);
        path = vec3f(0.075,0.041,0.14);
    }
    let paving = mix(path, path*1.8, border) * (0.88 + seed*0.21 - mortar*0.32);
    let floor_color = mix(paving,color*(0.94+0.06*sin(p.x+p.y)),smoothstep(4.35,4.42,d));
    return vec4f(light(s,floor_color,0.06),1.0);
}
