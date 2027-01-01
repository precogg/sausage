// A picture at another size. Larger: between the four nearest texels. Smaller: the mean of what a pixel covers, as light.
#include "post"

@slot(0) var<uniform> stage: Stage;
@each_view @slot(0) var image: texture_2d<f32>;
@slot(0) var smp: sampler;

fn covered(middle: vec2f) -> vec4f {
    let low = middle - stage.step.xy * 0.5;
    let high = middle + stage.step.xy * 0.5;
    let first = vec2i(floor(low));
    var sum = vec4f(0.0);
    var all = 0.0;
    // At most two texels to a pixel along each side, so it touches three.
    for (var y = 0; y < 3; y++) {
        for (var x = 0; x < 3; x++) {
            let texel = vec2f(first + vec2i(x, y));
            let part = max(min(high, texel + 1.0) - max(low, texel), vec2f(0.0));
            let w = part.x * part.y;
            if w > 0.0001 {
                let c = textureLoad(image, vec2i(clamp(texel + 0.5, stage.area.xy, stage.area.zw)), 0);
                let alpha = select(1.0, c.a, stage.step.w > 0.0);
                sum += vec4f(to_linear(c.rgb / max(alpha, 1e-6)) * alpha, alpha) * w;
                all += w;
            }
        }
    }
    let alpha = sum.a / all;
    return vec4f(to_srgb(sum.rgb / max(sum.a, 1e-6)) * alpha, alpha);
}

#include "screen_in"

@fragment fn main(screen: ScreenIn) -> @location(0) vec4f {
    let at = screen.at;
    let p = at.xy * stage.step.xy;
    if stage.step.x > 1.0 {
        let c = covered(p);
        return finished(stage, c.rgb, at.xy, c.a);
    }
    let uv = clamp(p, stage.area.xy, stage.area.zw) / vec2f(textureDimensions(image));
    let c = textureSampleLevel(image, smp, uv, 0.0);
    return finished(stage, c.rgb, at.xy, c.a);
}
