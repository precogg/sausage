#include "lighting"
#include "fog"

@fragment fn main(@location(0) @interpolate(perspective, centroid) world: vec3f, @location(1) normal: vec3f, @location(2) color: vec3f) -> @location(0) vec4f {
    let n = normalize(normal);
    let v = normalize(frame.eye.xyz - world);
    return vec4f(fogged_solid(stylised_light(color, n, v, 0.0, sun_visible(world, n)), world), 1.0);
}
