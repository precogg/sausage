// A corner of a canvas triangle (platform.UiVert2), in pixels from the top left.
struct Screen {
    size_px: vec2f,
}

@slot(0) var<uniform> screen: Screen;

struct Out {
    // As UiFrag in ui_io.part.saus.wgsl, which cannot be a field here.
    @location(0) local: vec2f,
    @location(1) corner: vec2f,
    @location(2) uv: vec2f,
    @location(3) color: vec4f,
    @location(4) @interpolate(flat) cell: vec4f,
    @location(5) @interpolate(flat) half_size: vec2f,
    @location(6) @interpolate(flat) border: vec4f,
    @location(7) @interpolate(flat) shadow: vec4f,
    @location(8) @interpolate(flat) shape: vec4f,
    @location(9) @interpolate(flat) shadow_at: vec3f,
    @builtin(position) clip: vec4f,
}

@vertex fn main(@location(0) at: vec2f, @location(1) uv: vec2f, @location(2) color: vec4f) -> Out {
    let ndc = at / screen.size_px * 2.0 - 1.0;
    return Out(
        at, uv, uv, color, vec4f(0.0, 0.0, 1.0, 1.0), vec2f(0.0), vec4f(0.0), vec4f(0.0), vec4f(0.0), vec3f(0.0),
        vec4f(ndc.x, -ndc.y, 0.0, 1.0),
    );
}
