// Half of a Gaussian blur, along one axis.
struct Blur {
    along: vec4f, // xy: one step, in uv
}

@slot(0) var<uniform> blur: Blur;
@slot(0) var image: texture_2d<f32>;
@slot(0) var smp: sampler;

@fragment fn main(@location(0) uv: vec2f) -> @location(0) vec4f {
    var sum = vec3f(0.0);
    var total = 0.0;
    for (var i = -8; i <= 8; i++) {
        let w = exp(f32(-i * i) / 18.0);
        sum += w * textureSampleLevel(image, smp, uv + f32(i) * blur.along.xy, 0.0).rgb;
        total += w;
    }
    return vec4f(sum / total, 1.0);
}
