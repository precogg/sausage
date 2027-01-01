// A panel that lies over both eyes, as a headset's compositor shows it, for the picture in a window (ADR 0121, slice 8).
struct Panel {
    @each_view view_proj: mat4x4f,
    corner: vec4f, // xyz: the top left one in the world
    across: vec4f, // xyz: from there to the top right one
    down: vec4f,   // xyz: and to the bottom left one
    how: vec4f,    // x: 1 when the texture's alpha counts
}
@slot(0) var<uniform> panel: Panel;

struct Out {
    @location(0) uv: vec2f,
    @location(1) @interpolate(flat) see_through: f32,
    @builtin(position) clip: vec4f,
}

@vertex fn main(@builtin(vertex_index) id: u32) -> Out {
    // Top left, bottom left, bottom right, and top left, bottom right, top right: against the clock, as the front of a mesh.
    let right = id == 2u || id == 4u || id == 5u;
    let low = id == 1u || id == 2u || id == 4u;
    let uv = vec2f(select(0.0, 1.0, right), select(0.0, 1.0, low));
    return Out(uv, panel.how.x, panel.view_proj * vec4f(panel.corner.xyz + panel.across.xyz * uv.x + panel.down.xyz * uv.y, 1.0));
}
