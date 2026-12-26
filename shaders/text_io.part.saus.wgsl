// What a glyph hands to its text effect (platform.GlyphQuad). glyph.vert repeats it.
struct TextGlyph {
    @location(0) glyph_uv: vec2f, // 0 to 1 across the glyph's own quad, from its top left
    @location(1) atlas_uv: vec2f,
    @location(2) @interpolate(flat) cell: vec4f,    // the quad's corners in the atlas
    @location(3) @interpolate(flat) color: vec4f,   // sRGB, not multiplied by alpha
    @location(4) @interpolate(flat) outline: vec4f,
    @location(5) @interpolate(flat) time: f32,      // seconds: of the text, and since this glyph appeared
    @location(6) @interpolate(flat) age: f32,
    @location(7) @interpolate(flat) glyph_index: u32,
    @location(8) @interpolate(flat) p: vec4f,       // p0..p3
}
