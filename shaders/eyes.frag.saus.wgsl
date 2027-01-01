// One eye of a picture with both, in a part of a window (ADR 0121).
@slot(0) var eyes: texture_2d_array<f32>;
@slot(0) var smooth_eyes: sampler;

struct Window {
    part: vec4f, // x, y, width and height in pixels
    eye: vec4f,  // x: which
}
@slot(0) var<uniform> window: Window;

@fragment fn main(@builtin(position) at: vec4f) -> @location(0) vec4f {
    return vec4f(textureSampleLevel(eyes, smooth_eyes, (at.xy - window.part.xy) / window.part.zw, i32(window.eye.x), 0.0).rgb, 1.0);
}
