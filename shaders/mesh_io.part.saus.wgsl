// What a mesh hands to its surface shader.
struct Surface {
    // At a place that the triangle covers. In the middle of a pixel at its edge, which may lie behind the next wall, that wall's
    // shadow would be a dark line in every corner of a room. The next three are from the same place: outside of the triangle, `uv`
    // would read the neighbour in an atlas, and `dpdx(uv)` has to belong to `dpdx(world)`.
    @location(0) @interpolate(perspective, centroid) world: vec3f,
    @location(1) @interpolate(perspective, centroid) normal: vec3f, // interpolated: normalize it
    @location(2) @interpolate(perspective, centroid) uv: vec2f,
    @location(3) @interpolate(perspective, centroid) uv2: vec2f,
    @location(4) @interpolate(flat) inst: vec4u,  // DrawMesh.inst_0..3; of a KeptMesh with those of the DrawKept
    @location(5) @interpolate(flat) param: vec4f, // DrawMesh.param_0..3
    @location(6) extra_0: vec4f,
    @location(7) @interpolate(flat) extra_1: vec4f,
    @location(8) color: vec4f, // of the vertices times DrawMesh.tint, linear; white for a mesh with neither
    @location(9) glow: f32,    // how much of its color the vertex gives off as light, 0 to 1; 0 for a mesh that does not glow
    @builtin(front_facing) front: bool, // false only on the back of a MAT_DOUBLE_SIDED material
}
