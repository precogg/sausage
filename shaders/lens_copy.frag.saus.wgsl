// A pane that wants nothing, as it is.
@slot(0) var scene: texture_2d<f32>;

@fragment fn main(@builtin(position) at: vec4f) -> @location(0) vec4f {
    return textureLoad(scene, vec2i(at.xy), 0);
}
