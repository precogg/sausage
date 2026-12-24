// A darkened shade of the surface it outlines, so touching bodies of one colour still read as separate.
@slot(0) var base: texture_2d<f32>;
@slot(0) var base_smp: sampler;

@fragment fn main(@location(2) uv: vec2f, @location(7) @interpolate(flat) extra: vec4f, @location(8) color: vec4f) -> @location(0) vec4f {
    return vec4f(textureSample(base, base_smp, uv).rgb * color.rgb * 0.3 * extra.x, 1.0);
}
