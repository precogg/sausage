// Include this in a UI effect, a fragment shader for the boxes and canvas triangles of the 2D draw list, and write
//
//     @fragment fn main(f: UiFrag) -> @location(0) vec4f
//
// The result is what the display shows (sRGB, not linear light) with the color already multiplied by its alpha, whatever the
// blend mode: `paint` makes it from a color and an alpha. End with `dress(f, fill)`, which gives a box its round corners,
// border and shadow around your fill, and returns the fill alone on a triangle. `plain(f)` is the built-in look. A file
// x.saus.wgsl in a game's assets/ is cooked by itself, and including this part is what makes it a UI effect. Hand what
// platform.Assets.read gives to platform.Render.add_ui_fx. The declarations below are the whole interface: add no resources of
// your own.
#include "common"
#include "ui_io"

// Of the platform.UiCmd.
struct UiFxParams {
    p0: vec4f, // params[0..4]
    p1: vec4f, // params[4..8]
    time: f32,           // seconds, of a clock that the game keeps
    reduced_motion: u32, // not 0 when the player wants less motion: hold still, or move little
    tex_0_is_linear: u32, // the sampler already decoded sRGB; `texel` minds it
    tex_1_is_linear: u32,
}

@slot(0) var<uniform> ui_fx: UiFxParams;

// White where the command names no texture.
@slot(0) var tex_0: texture_2d<f32>;
@slot(0) var smp_0: sampler;
@slot(1) var tex_1: texture_2d<f32>;
@slot(1) var smp_1: sampler;

// A color that came in one number: `ui.Color.packed`.
fn color_of(packed: f32) -> vec3f {
    let code = u32(packed);
    return vec3f(f32(code >> 16u), f32((code >> 8u) & 255u), f32(code & 255u)) / 255.0;
}

fn paint(color: vec3f, alpha: f32) -> vec4f {
    return vec4f(color * alpha, alpha);
}

fn over(top: vec4f, below: vec4f) -> vec4f {
    return top + below * (1.0 - top.a);
}

fn is_triangle(f: UiFrag) -> bool {
    return f.half_size.x == 0.0;
}

// `f.uv`, but never beyond the box, where an atlas has other things.
fn uv_inside(f: UiFrag) -> vec2f {
    return select(clamp(f.uv, min(f.cell.xy, f.cell.zw), max(f.cell.xy, f.cell.zw)), f.uv, is_triangle(f));
}

// The first texture as sRGB, not multiplied by alpha.
fn texel(f: UiFrag) -> vec4f {
    let t = textureSample(tex_0, smp_0, uv_inside(f));
    return vec4f(select(t.rgb, to_srgb(t.rgb), ui_fx.tex_0_is_linear != 0u), t.a);
}

// The second one, anywhere.
fn texel_1(uv: vec2f) -> vec4f {
    let t = textureSample(tex_1, smp_1, uv);
    return vec4f(select(t.rgb, to_srgb(t.rgb), ui_fx.tex_1_is_linear != 0u), t.a);
}

// How much of the pixel is inside of a box around the origin of `at`. The box's own px become px of the screen through the
// slope of `f.local`, which is the same everywhere in the box, so edges are one pixel wide however it is turned or slanted.
fn covered(f: UiFrag, at: vec2f, half_size: vec2f, radius: f32, soft: bool) -> f32 {
    let step_x = dpdx(f.local);
    let step_y = dpdy(f.local);
    let px = max(vec2f(length(vec2f(step_x.x, step_y.x)), length(vec2f(step_x.y, step_y.y))), vec2f(1e-6));
    if !soft {
        // A pixel whose middle is right on an edge belongs to the box on the right of it, or below: neighbours leave no seam.
        let nudge = 0.001 * px;
        return select(0.0, 1.0, all(at >= -half_size - nudge) && all(at < half_size - nudge));
    }
    let near = (half_size - abs(at)) / px;
    let far = (-half_size - abs(at)) / px;
    let sides = max(saturate(near + 0.5) - saturate(far + 0.5), vec2f(0.0));
    var inside = sides.x * sides.y;
    let r = min(radius, min(half_size.x, half_size.y));
    let q = abs(at) - half_size + r;
    if r > 0.0 && q.x > 0.0 && q.y > 0.0 {
        let away = q / length(q) * sign(at);
        let slope = max(length(vec2f(dot(away, step_x), dot(away, step_y))), 1e-6);
        inside = min(inside, saturate((r - length(q)) / slope + 0.5));
    }
    return inside;
}

// How many px of the target the box is wide and high, however its own px are scaled, such as by a `ui` stage; 0 on a triangle.
// A box as large as a pane is a layer over the pane's finished picture (ADR 0061): this is the pane's size.
fn box_px(f: UiFrag) -> vec2f {
    let step_x = dpdx(f.local);
    let step_y = dpdy(f.local);
    let px = max(vec2f(length(vec2f(step_x.x, step_y.x)), length(vec2f(step_x.y, step_y.y))), vec2f(1e-6));
    return 2.0 * f.half_size / px;
}

// The radius of a round box that grows on all sides. A square one stays square.
fn grown(radius: f32, by: f32) -> f32 {
    return select(0.0, max(radius + by, 0.0), radius > 0.0);
}

// `fill` (sRGB, not multiplied by alpha) in the shape of the box: the shadow, on it the fill, on it the border.
fn dress(f: UiFrag, fill: vec4f) -> vec4f {
    if is_triangle(f) {
        return paint(fill.rgb, fill.a);
    }
    let width = f.shape.x;
    let radius = f.shape.y;
    let outside = f.shape.z;
    let soft = f.shape.w > 0.0;
    var result = paint(fill.rgb, fill.a);
    if width > 0.0 {
        // A border replaces the fill, so a translucent one shows no fill through it.
        let inner = covered(f, f.local, f.half_size + outside - width, grown(radius, outside - width), true);
        result = mix(paint(f.border.rgb, f.border.a), result, inner);
    }
    result *= covered(f, f.local, f.half_size + outside, grown(radius, outside), soft);
    if f.shadow.a > 0.0 {
        let grow = f.shadow_at.z;
        result = over(result, paint(f.shadow.rgb, f.shadow.a) * covered(f, f.local - f.shadow_at.xy, f.half_size + grow, grown(radius, grow), soft));
    }
    return result;
}

fn plain(f: UiFrag) -> vec4f {
    return dress(f, f.color * texel(f));
}
