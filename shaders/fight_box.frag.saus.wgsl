// It takes all that box.vert gives though it reads only the place: Direct3D 12 links the two by register (ADR 0069).
#include "fight"

@fragment fn main(
    @location(0) @interpolate(perspective, centroid) world: vec3f, @location(1) normal: vec3f, @location(2) color: vec3f, @builtin(position) at: vec4f,
) -> @location(0) vec4f { return fight_at(at); }
