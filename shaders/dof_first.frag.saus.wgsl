// The scene at half the size, and in alpha the radius of its blur in texels of that size, negative before the focus.
#include "dof"

@each_view @slot(0) var scene: texture_2d<f32>;

#include "screen_in"

@fragment fn main(screen: ScreenIn) -> @location(0) vec4f {
    let at = screen.at;
    let corner = lens.from_.xy + in_pane(at) * lens.from_.zw - 0.5;
    var colors: array<vec3f, 4>;
    var radii: vec4f;
    for (var i = 0; i < 4; i++) {
        let p = vec2f(load_at(corner + vec2f(f32(i & 1), f32(i >> 1)), lens.from_)) + 0.5;
        let r = radius_at(p);
        // The color of something nearer is in its own blur, or stays sharp. It has no part in that of what is behind it.
        let near = nearest_to(p, r);
        let away = select(vec2f(0.0), near.xy * lens.a.y, near.z < r - 0.5);
        colors[i] = safe(textureLoad(scene, load_at(p - away, lens.from_), 0).rgb);
        radii[i] = r;
    }
    // At an edge a mean of the two sides is neither. The one that is blurred more is worth more: the other is drawn at full size.
    let low = min(min(radii.x, radii.y), min(radii.z, radii.w));
    let high = max(max(radii.x, radii.y), max(radii.z, radii.w));
    let radius = select(high, low, -low > high);
    let w = max(1.0 - abs(radii - radius), vec4f(0.0)) + 1e-4;
    let c = colors[0] * w.x + colors[1] * w.y + colors[2] * w.z + colors[3] * w.w;
    return vec4f(c / dot(w, vec4f(1.0)), radius);
}
