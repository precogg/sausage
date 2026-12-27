// Keeps what is bright enough to glow.
@slot(0) var scene: texture_2d<f32>;
@slot(0) var smp: sampler;

@fragment fn main(@location(0) uv: vec2f) -> @location(0) vec4f {
    let c = textureSampleLevel(scene, smp, uv, 0.0).rgb;
    return vec4f(c * smoothstep(0.35, 1.2, max(c.r, max(c.g, c.b))), 1.0);
}
