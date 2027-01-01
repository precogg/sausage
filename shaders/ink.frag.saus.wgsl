// A darkened shade of the surface it outlines, so touching bodies of one colour still read as separate.
@slot(0) var base: texture_2d<f32>;
@slot(0) var base_smp: sampler;

@fragment fn main(@location(0) uv: vec2f, @location(1) light: f32, @location(2) color: vec3f, @location(3) fog: vec4f) -> @location(0) vec4f {
    return vec4f(textureSample(base, base_smp, uv).rgb * color * 0.3 * light * (1.0 - fog.a) + fog.rgb, 1.0);
}
