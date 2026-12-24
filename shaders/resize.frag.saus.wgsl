// A picture at another size. Larger: between the four nearest texels. Smaller: the mean of what a pixel covers, as light.
#include "post"

@slot(0) var<uniform> stage: Stage;
@slot(0) var image: texture_2d<f32>;
@slot(0) var smp: sampler;

fn covered(middle: vec2f) -> vec3f {
    let low = middle - stage.step.xy * 0.5;
    let high = middle + stage.step.xy * 0.5;
    let first = vec2i(floor(low));
    var sum = vec3f(0.0);
    var all = 0.0;
    // At most two texels to a pixel along each side, so it touches three.
    for (var y = 0; y < 3; y++) {
        for (var x = 0; x < 3; x++) {
            let texel = vec2f(first + vec2i(x, y));
            let part = max(min(high, texel + 1.0) - max(low, texel), vec2f(0.0));
            let w = part.x * part.y;
            if w > 0.0001 {
                sum += to_linear(textureLoad(image, vec2i(clamp(texel + 0.5, stage.area.xy, stage.area.zw)), 0).rgb) * w;
                all += w;
            }
        }
    }
    return to_srgb(sum / all);
}

@fragment fn main(@builtin(position) at: vec4f) -> @location(0) vec4f {
    let p = at.xy * stage.step.xy;
    if stage.step.x > 1.0 {
        return finished(stage, covered(p), at.xy);
    }
    let uv = clamp(p, stage.area.xy, stage.area.zw) / vec2f(textureDimensions(image));
    return finished(stage, textureSampleLevel(image, smp, uv, 0.0).rgb, at.xy);
}
