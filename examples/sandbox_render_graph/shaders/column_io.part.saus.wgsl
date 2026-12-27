// What a column's vertices hand to its pixels.
// centroid: with multisampling, values read past a triangle's edge can blow up into NaN, which blurs into a hole.
struct Column {
    @location(0) @interpolate(perspective, centroid) normal: vec3f,
    @location(1) @interpolate(perspective, centroid) rim: f32,
    @location(2) @interpolate(perspective, centroid) heat: f32,
    @location(3) @interpolate(perspective, centroid) shade: f32,
    @location(4) @interpolate(perspective, centroid) below: f32, // distance down from the top
    @location(5) @interpolate(perspective, centroid) fade: f32,
    @builtin(position) clip: vec4f,
}
