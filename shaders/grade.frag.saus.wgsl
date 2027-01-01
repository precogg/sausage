// The light of one pane made into a picture. What light does comes first, on linear light: the lens, its glow, the exposure and
// the color of the light. The curve goes to the display. What a painter does comes after it, on what the display shows, where
// equal steps look equal: brightness, contrast, saturation, lift, gamma, gain, and the table, which was painted there too.
// Vignette and flash are laid over all of it, so that they have the color they were given.
#include "post"
#include "curve"
#include "lens_read"

struct Grade {
    pane: vec4f,      // where it begins and its size, in texels of the scene
    tone: vec4f,      // x: exposure; y: 1 over the curve's white; z: platform.Tonemap; w: clipping is shown
    balance_r: vec4f, // rows of a matrix for linear light
    balance_g: vec4f,
    balance_b: vec4f,
    bcs: vec4f,       // brightness, contrast, saturation; w: lut_amount
    lift: vec4f,      // w: how many colors the table has along each side, 0 for none
    gamma: vec4f,     // 1 over it; w: not 0 when lift, gamma or gain do anything
    gain: vec4f,
    glow: vec4f,      // x: bloom; y: platform.BloomBlend; z: shafts
    @each_view middle: vec4f, // xy: where the camera looks straight ahead in the pane, -1 to 1. What goes around the middle goes around it
    vignette: vec4f,  // w: how much
    shape: vec4f,     // xy: the vignette's inner and outer edge; z: aberration, as a part of the pane's width
    flash: vec4f,     // w: how much
    pre_gain: vec4f,  // rgb: a filter before the lens, along with the exposure
}

@slot(0) var<uniform> stage: Stage;
@slot(1) var<uniform> grade: Grade;
@each_view @slot(0) var scene: texture_2d<f32>;
@slot(0) var scene_smp: sampler;
@each_view @slot(1) var bloom_map: texture_2d<f32>;
@slot(1) var bloom_smp: sampler;
@each_view @slot(2) var shaft_map: texture_2d<f32>;
@slot(2) var shaft_smp: sampler;
@slot(3) var lut: texture_2d<f32>;
@slot(3) var lut_smp: sampler;

fn scene_at(px: vec2f) -> vec3f {
    let at = clamp(px, stage.area.xy, stage.area.zw);
    // More is no number to go on with.
    return min(max(textureSampleLevel(scene, scene_smp, at / vec2f(textureDimensions(scene)), 0.0).rgb, vec3f(0.0)), vec3f(65504.0));
}

fn glow_uv(px: vec2f, size: vec2f) -> vec2f {
    return lens_uv(px, grade.pane, size, vec2f(textureDimensions(scene)));
}

// Red goes out from the middle and blue goes in, more toward the edges. Six steps between them, so that it is a smear of
// colors and not three pictures.
fn parted(px: vec2f) -> vec3f {
    let from_middle = (px - grade.pane.xy) / grade.pane.zw * 2.0 - 1.0 - grade.middle.xy;
    let off = from_middle * grade.pane.zw / grade.pane.z;
    let most = off * length(off) * grade.shape.z * grade.pane.z * 0.5;
    var sum = vec3f(0.0);
    var all = vec3f(0.0);
    for (var i = 0; i < 6; i++) {
        let t = f32(i) / 5.0 * 2.0 - 1.0;
        let w = vec3f(saturate(-t), 1.0 - abs(t), saturate(t));
        sum += scene_at(px + most * t) * w;
        all += w;
    }
    return sum / all;
}

fn soft_light(c: vec3f, glow: vec3f) -> vec3f {
    let low = 4.0 * c * (4.0 * c + 1.0) * (c - 1.0) + 7.0 * c;
    return c + saturate(glow) * select(sqrt(c) - c, low, c <= vec3f(0.25));
}

fn from_table(c: vec3f, n: f32) -> vec3f {
    let at = c * (n - 1.0);
    let slice = min(floor(at.b), n - 1.0);
    let uv = vec2f((at.r + 0.5) / (n * n), (at.g + 0.5) / n);
    let a = textureSampleLevel(lut, lut_smp, uv + vec2f(slice / n, 0.0), 0.0).rgb;
    let b = textureSampleLevel(lut, lut_smp, uv + vec2f(min(slice + 1.0, n - 1.0) / n, 0.0), 0.0).rgb;
    return mix(a, b, at.b - slice);
}

fn lit(c: vec3f) -> vec3f {
    let light = c * grade.tone.x * grade.pre_gain.rgb;
    let balanced = max(vec3f(dot(grade.balance_r.xyz, light), dot(grade.balance_g.xyz, light), dot(grade.balance_b.xyz, light)), vec3f(0.0));
    return curve(grade.tone.z, grade.tone.y, balanced);
}

#include "screen_in"

@fragment fn main(screen: ScreenIn) -> @location(0) vec4f {
    let at = screen.at;
    let px = at.xy * stage.step.xy;
    var light = vec3f(0.0);
    if grade.shape.z > 0.0 {
        light = parted(px);
    } else {
        light = scene_at(px);
    }
    var alpha = 1.0;
    if stage.step.w > 0.0 {
        let uv = clamp(px, stage.area.xy, stage.area.zw) / vec2f(textureDimensions(scene));
        alpha = textureSampleLevel(scene, scene_smp, uv, 0.0).a;
        light /= max(alpha, 1e-6);
    }
    var glow = vec3f(0.0);
    if grade.glow.x > 0.0 {
        glow = textureSampleLevel(bloom_map, bloom_smp, glow_uv(px, vec2f(textureDimensions(bloom_map))), 0.0).rgb * grade.glow.x;
        light += glow * (1.0 - grade.glow.y);
    }
    if grade.glow.z > 0.0 {
        light += textureSampleLevel(shaft_map, shaft_smp, glow_uv(px, vec2f(textureDimensions(shaft_map))), 0.0).rgb;
    }
    let shown = lit(light);
    var lost = any(shown > vec3f(1.001));
    var c = to_srgb(saturate(shown));
    if grade.glow.x * grade.glow.y > 0.0 {
        c = soft_light(c, to_srgb(saturate(lit(glow))));
    }
    c = mix(vec3f(0.5), c * grade.bcs.x, grade.bcs.y);
    c = mix(vec3f((c.r + c.g + c.b) / 3.0), c, grade.bcs.z);
    if grade.gamma.w > 0.0 {
        c = pow(max(grade.gain.rgb * (c + grade.lift.rgb * (1.0 - c)), vec3f(0.0)), grade.gamma.rgb);
    }
    lost = lost || any(c > vec3f(1.001));
    c = saturate(c);
    if grade.lift.w > 0.0 {
        c = mix(c, from_table(c, grade.lift.w), grade.bcs.w);
    }
    if grade.vignette.w > 0.0 {
        let r = length((px - grade.pane.xy) / grade.pane.zw * 2.0 - 1.0 - grade.middle.xy) * 0.70710678;
        c = mix(c, grade.vignette.rgb, grade.vignette.w * smoothstep(grade.shape.x, grade.shape.y, r));
    }
    c = mix(c, grade.flash.rgb, grade.flash.w);
    if grade.tone.w > 0.0 {
        let dark = all(c < vec3f(0.5 / 255.0));
        c = vec3f(luma_of(c)) * 0.8;
        c = select(c, vec3f(1.0, 0.0, 0.0), lost);
        c = select(c, vec3f(0.0, 0.0, 1.0), dark);
    }
    return finished(stage, c * alpha, at.xy, alpha);
}
