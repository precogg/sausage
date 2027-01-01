// One UI quad per instance (platform.UiQuad), in pixels from the top left.
struct Screen {
    size_px: vec2f,
}

@slot(0) var<uniform> screen: Screen;

struct Quad {
    @location(0) rect: vec4f, // x, y, w, h
    @location(1) fill: vec4f,
    @location(2) border: vec4f,
    @location(3) shape: vec2f, // border width, corner radius
}
struct Out {
    @location(0) local: vec2f, // px from the centre
    @location(1) uv: vec2f,
    @location(2) @interpolate(flat) half_size: vec2f,
    @location(3) @interpolate(flat) fill: vec4f,
    @location(4) @interpolate(flat) border: vec4f,
    @location(5) @interpolate(flat) shape: vec2f,
    @builtin(position) clip: vec4f,
}

const CORNERS = array<vec2f, 6>(vec2f(0, 0), vec2f(1, 0), vec2f(1, 1), vec2f(0, 0), vec2f(1, 1), vec2f(0, 1));

@vertex fn main(q: Quad, @builtin(vertex_index) id: u32) -> Out {
    let uv = CORNERS[id];
    let half_size = q.rect.zw * 0.5;
    let shape = vec2f(select(0.0, q.shape.x, q.border.a > 0.0), clamp(q.shape.y, 0.0, min(half_size.x, half_size.y)));
    let ndc = (q.rect.xy + uv * q.rect.zw) / screen.size_px * 2.0 - 1.0;
    return Out((uv - 0.5) * q.rect.zw, uv, half_size, q.fill, q.border, shape, vec4f(ndc.x, -ndc.y, 0.0, 1.0));
}
