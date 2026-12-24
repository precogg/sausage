// A mesh in the color of its batch (platform.DebugView.Batches), lit a little from above and the front to show its shape.
@slot(0) var<uniform> color: vec4f;

@fragment fn main(@location(1) normal: vec3f) -> @location(0) vec4f {
    let light = 0.7 + 0.3 * dot(normalize(normal), normalize(vec3f(0.3, 0.8, 0.5)));
    return vec4f(color.rgb * light, 1.0);
}
