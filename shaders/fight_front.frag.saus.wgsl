// The nearest solid thing of each pixel, as its number: packages/render/src/fights.blood. It reads nothing of the vertex
// shader, so it fits that of boxes and that of meshes.
@slot(0) var<uniform> who: vec4f; // x: the low byte of the number; y: the high one; both over 255

@fragment fn main() -> @location(0) vec4f { return vec4f(who.xy, 0.0, 1.0); }
