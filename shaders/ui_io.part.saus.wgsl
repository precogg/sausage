// What a box or a canvas triangle hands to its fragment shader (platform.UiQuad2, platform.UiVert2). ui_quad.vert and
// ui_tri.vert repeat it.
struct UiFrag {
    @location(0) local: vec2f,     // px from the middle of the box, before its transform; on a triangle px of the target
    @location(1) corner: vec2f,    // 0 to 1 across the box, from its top left, and beyond it in a border or shadow; on a triangle uv
    @location(2) uv: vec2f,        // where in the textures; `texel` keeps it inside of the box
    @location(3) color: vec4f,     // sRGB, not multiplied by alpha: the fill, or between the colors of the triangle's corners
    @location(4) @interpolate(flat) cell: vec4f,      // the uv of the box's corners: left, top, right, bottom
    @location(5) @interpolate(flat) half_size: vec2f, // of the box in its own px; 0 on a triangle
    @location(6) @interpolate(flat) border: vec4f,
    @location(7) @interpolate(flat) shadow: vec4f,
    @location(8) @interpolate(flat) shape: vec4f,     // border width, corner radius, how much of the border is outside, 1 for soft edges
    @location(9) @interpolate(flat) shadow_at: vec3f, // how far right and down, and how much larger on each side
}
