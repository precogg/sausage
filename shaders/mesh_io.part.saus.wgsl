// What a mesh hands to its surface shader.
struct Surface {
    @location(0) world: vec3f,
    @location(1) normal: vec3f, // interpolated: normalize it
    @location(2) uv: vec2f,
    @location(3) uv2: vec2f,
    @location(4) @interpolate(flat) inst: vec4u,  // DrawMesh.inst_0..3; of a KeptMesh with those of the DrawKept
    @location(5) @interpolate(flat) param: vec4f, // DrawMesh.param_0..3
    @location(6) extra_0: vec4f,
    @location(7) @interpolate(flat) extra_1: vec4f,
    @location(8) color: vec4f, // of the vertices, linear; white for a mesh without colors
    @builtin(front_facing) front: bool, // false only on the back of a MAT_DOUBLE_SIDED material
}
