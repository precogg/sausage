// Fills a tile of a shadow map with the far end of its depth: a pass can clear only a whole texture.
@vertex fn main(@builtin(vertex_index) id: u32) -> @builtin(position) vec4f {
    let uv = vec2f(f32((id << 1u) & 2u), f32(id & 2u));
    return vec4f(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 1.0, 1.0);
}
