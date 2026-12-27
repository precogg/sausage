// What particle.vert and ribbon.vert hand to particle.frag.
struct Out {
    @location(0) uv: vec2f,
    @location(1) color: vec4f, // linear
    @location(2) metres: f32,  // ahead of the camera
    @location(3) @interpolate(flat) how: vec2u, // platform.VfxBlend, and whether to fade near surfaces
    @builtin(position) clip: vec4f,
}
