// What fullscreen.vert hands to the fragment shader of a pass over the whole picture. `uv` is there whether it is read or
// not: Direct3D 12 links the two by register, and without it the position would be looked for in the register of `uv`
// (ADR 0069). Take it as `@fragment fn main(screen: ScreenIn)`.
struct ScreenIn {
    @location(0) uv: vec2f,
    @builtin(position) at: vec4f,
}
