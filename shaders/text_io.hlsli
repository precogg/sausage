// What a glyph hands to its text effect (platform.GlyphQuad).
struct TextGlyph {
    float2 glyph_uv : TEXCOORD0; // 0 to 1 across the glyph's own quad, from its top left
    float2 atlas_uv : TEXCOORD1;
    nointerpolation float4 cell : TEXCOORD2; // the quad's corners in the atlas
    nointerpolation float4 color : TEXCOORD3; // sRGB, not multiplied by alpha
    nointerpolation float4 outline : TEXCOORD4;
    nointerpolation float time : TEXCOORD5; // seconds: of the text, and since this glyph appeared
    nointerpolation float age : TEXCOORD6;
    nointerpolation uint glyph_index : TEXCOORD7;
    nointerpolation float4 p : TEXCOORD8; // p0..p3
};
