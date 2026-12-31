struct Veil {
    look: vec4f, // x: opacity
}

@slot(0) var<uniform> veil: Veil;

@fragment fn main(
    @location(0) @interpolate(perspective, centroid) at: vec2f, @location(1) @interpolate(perspective, centroid) strength: f32,
) -> @location(0) vec4f {
    let folds = 0.75 + 0.25 * sin(at.x * 6.2831853 * 24.0);
    // Rounding can still take y past 1, and pow of a negative is NaN.
    let a = veil.look.x * strength * folds * pow(saturate(1.0 - at.y), 1.6);
    return vec4f(vec3f(0.03, 0.5, 0.56) * a, a);
}
