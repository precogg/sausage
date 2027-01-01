// The scene with its blurred parts, at full size.
#include "dof"

@each_view @slot(0) var scene: texture_2d<f32>;
@each_view @slot(2) var far_blur: texture_2d<f32>;
@slot(2) var far_smp: sampler;
@each_view @slot(3) var near_blur: texture_2d<f32>;
@slot(3) var near_smp: sampler;

// lens.c: the pane in the blurred ones

#include "screen_in"

@fragment fn main(screen: ScreenIn) -> @location(0) vec4f {
    let at = screen.at;
    let sharp = textureLoad(scene, vec2i(at.xy), 0);
    let radius = radius_at(at.xy);
    let small = lens.c.xy + in_pane(at) * lens.c.zw;
    let place = inside(small, lens.c) / vec2f(textureDimensions(far_blur));
    let far = textureSampleLevel(far_blur, far_smp, place, 0.0);
    let near = textureSampleLevel(near_blur, near_smp, place, 0.0);
    var c = safe(sharp.rgb);
    let around = nearest_to(at.xy, radius);
    let least = around.z;
    let clean = safe(textureLoad(scene, load_at(at.xy - around.xy * lens.a.y, lens.from_), 0).rgb);
    // The blur of something near has its color in it already.
    if least < min(radius, 0.0) - 1.0 { c = clean; }
    if far.a > 0.01 {
        let behind = stretched(far.rgb / far.a);
        if radius > 0.0 {
            var blurred = behind;
            if least < min(radius - 0.5, 1.0) && least > -1.0 {
                // The edge of something sharp, as far as it differs from what is behind it.
                let differs = abs(c - clean);
                let share = max(differs.r, max(differs.g, differs.b)) / max(max(luma(c) + luma(clean), 0.0), 1e-3);
                blurred = mix(behind, c, saturate(share * 8.0));
            }
            c = mix(c, blurred, smoothstep(0.2, 1.6, radius));
        } else if radius < 0.0 {
            c = mix(c, behind, far.a * smoothstep(0.5, 2.0, -radius));
        }
    }
    return vec4f(c * (1.0 - near.a) + stretched(near.rgb / max(near.a, 1e-4)) * near.a, sharp.a);
}
