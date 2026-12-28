struct Out {
    @location(0) uv: vec2f,
    @builtin(position) clip: vec4f,
}

@vertex fn main(@builtin(vertex_index) id: u32) -> Out {
    let uv = vec2f(f32((id << 1u) & 2u), f32(id & 2u));
    return Out(uv, vec4f(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0));
}
