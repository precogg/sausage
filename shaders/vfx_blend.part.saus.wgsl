// `platform.VfxBlend`, all with one blend state: the result is premultiplied, and adds light where its alpha is 0.
fn blended(texel: vec4f, color: vec4f, blend: u32) -> vec4f {
    let rgb = texel.rgb * color.rgb * color.a * select(1.0, texel.a, blend != 1u);
    return vec4f(rgb, select(texel.a * color.a, 0.0, blend == 2u));
}
