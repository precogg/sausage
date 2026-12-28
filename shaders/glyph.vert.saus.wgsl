// One quad per platform.GlyphQuad, in pixels from the top left. It slants and then turns about its middle.
struct Screen {
    size_px: vec2f,
}

@slot(0) var<uniform> screen: Screen;

struct Glyph {
    @location(0) rect: vec4f, // x, y, w, h before it slants and turns
    @location(1) bend: vec2f, // clockwise turn in radians, and how far to the right a pixel further up goes
    @location(2) uv: vec4f,
    @location(3) color: vec4f,
    @location(4) outline: vec4f,
    @location(5) times: vec2f,
    @location(6) index: u32,
    @location(7) p: vec4f,
}
struct Out {
    // As TextGlyph in text_io.part.saus.wgsl, which cannot be a field here.
    @location(0) glyph_uv: vec2f,
    @location(1) atlas_uv: vec2f,
    @location(2) @interpolate(flat) cell: vec4f,
    @location(3) @interpolate(flat) color: vec4f,
    @location(4) @interpolate(flat) outline: vec4f,
    @location(5) @interpolate(flat) time: f32,
    @location(6) @interpolate(flat) age: f32,
    @location(7) @interpolate(flat) glyph_index: u32,
    @location(8) @interpolate(flat) p: vec4f,
    @builtin(position) clip: vec4f,
}

const CORNERS = array<vec2f, 6>(vec2f(0, 0), vec2f(1, 0), vec2f(1, 1), vec2f(0, 0), vec2f(1, 1), vec2f(0, 1));

@vertex fn main(q: Glyph, @builtin(vertex_index) id: u32) -> Out {
    let corner = CORNERS[id];
    var at = (corner - 0.5) * q.rect.zw;
    at.x -= at.y * q.bend.y;
    let s = sin(q.bend.x);
    let c = cos(q.bend.x);
    at = vec2f(at.x * c - at.y * s, at.x * s + at.y * c);
    let ndc = (q.rect.xy + q.rect.zw * 0.5 + at) / screen.size_px * 2.0 - 1.0;
    return Out(
        corner, mix(q.uv.xy, q.uv.zw, corner), q.uv, q.color, q.outline, q.times.x, q.times.y, q.index, q.p,
        vec4f(ndc.x, -ndc.y, 0.0, 1.0),
    );
}
