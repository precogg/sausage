// FidelityFX Super Resolution 1.0, second half (RCAS): as sharp as it can be without a color that was not there.
// After ffx_fsr1.h, Copyright (c) 2021 Advanced Micro Devices, Inc., MIT license.
#include "post"

@slot(0) var<uniform> stage: Stage;
@each_view @slot(0) var image: texture_2d<f32>;
@slot(0) var smp: sampler;

fn texel(p: vec2f) -> vec3f {
    return textureLoad(image, vec2i(clamp(p, stage.area.xy, stage.area.zw)), 0).rgb;
}

#include "screen_in"

@fragment fn main(screen: ScreenIn) -> @location(0) vec4f {
    let at = screen.at;
    let b = texel(at.xy + vec2f(0.0, -1.0));
    let d = texel(at.xy + vec2f(-1.0, 0.0));
    let center = textureLoad(image, vec2i(clamp(at.xy, stage.area.xy, stage.area.zw)), 0);
    let e = center.rgb;
    let f = texel(at.xy + vec2f(1.0, 0.0));
    let h = texel(at.xy + vec2f(0.0, 1.0));
    let low = min(min(b, d), min(f, h));
    let high = max(max(b, d), max(f, h));
    // How much of the neighbours can be taken away before the result leaves 0 to 1. The original divides by 0 for black and white.
    let to_black = min(low, e) / max(4.0 * high, vec3f(1e-5));
    let to_white = (1.0 - max(high, e)) / min(4.0 * low - 4.0, vec3f(-1e-5));
    let most = max(-to_black, to_white);
    let lobe = max(-(0.25 - 1.0 / 16.0), min(max(most.r, max(most.g, most.b)), 0.0)) * stage.step.z;
    return finished(stage, (lobe * (b + d + h + f) + e) / (4.0 * lobe + 1.0), at.xy, center.a);
}
