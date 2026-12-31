// A mesh in the color of its batch (platform.DebugView.Batches), lit a little from above and the front to show its shape.
// It takes all of a Surface though it reads only the normal: Direct3D 12 links it to the vertex shader by register (ADR 0069).
#include "mesh_io"

@slot(0) var<uniform> color: vec4f;

@fragment fn main(s: Surface) -> @location(0) vec4f {
    let light = 0.7 + 0.3 * dot(normalize(s.normal), normalize(vec3f(0.3, 0.8, 0.5)));
    return vec4f(color.rgb * light, 1.0);
}
