// What the passes from the scene to the picture share. push_stage in packages/render/src/pass_post.blood writes a Stage, field for field.
// Between these passes a color is what the display shows (sRGB, 0 to 1), with luma in alpha for FXAA unless the sky is transparent.
#include "common"

struct Stage {
    area: vec4f,   // the middles of the first and the last texel that the pane has in what is read
    step: vec4f,   // xy: texels of it for one pixel of the target; z: how sharp; w: keep coverage
    finish: vec4f, // x: grain; y: its size in px; z: dither is on; w: this is the picture
    seed: vec4u,   // x: another one for each moment; y: the target makes sRGB of linear light by itself, so this is undone here
}

fn luma_of(c: vec3f) -> f32 {
    return dot(c, vec3f(0.299, 0.587, 0.114));
}

fn chance(cell: vec2i, seed: u32) -> f32 {
    var h = (u32(cell.x) * 0x8da6b343u) ^ (u32(cell.y) * 0xd8163841u) ^ (seed * 0x9e3779b1u);
    h = (h ^ (h >> 16u)) * 0x7feb352du;
    h = (h ^ (h >> 15u)) * 0x846ca68bu;
    h = h ^ (h >> 16u);
    return f32(h >> 8u) / 16777216.0 * 2.0 - 1.0;
}

// Divided by the length of the weights: else the middle of a cell would be rougher than its edge, and show the grid.
fn grain_at(px: vec2f, size: f32, seed: u32) -> f32 {
    let at = px / size;
    let cell = vec2i(floor(at));
    let f = smoothstep(vec2f(0.0), vec2f(1.0), fract(at));
    let w = vec4f((1.0 - f.x) * (1.0 - f.y), f.x * (1.0 - f.y), (1.0 - f.x) * f.y, f.x * f.y);
    let v = vec4f(chance(cell, seed), chance(cell + vec2i(1, 0), seed), chance(cell + vec2i(0, 1), seed), chance(cell + vec2i(1, 1), seed));
    return dot(w, v) / length(w);
}

fn weave(px: vec2f) -> f32 {
    return fract(52.9829189 * fract(dot(px, vec2f(0.06711056, 0.00583715))));
}

// Grain and dither come last: what makes a picture larger or sharper would do it to them too.
fn finished(s: Stage, color: vec3f, px: vec2f, alpha: f32) -> vec4f {
    var c = saturate(color);
    if s.finish.x > 0.0 {
        // Film has grain in what is grey, and none in what is black or burnt out.
        let l = saturate(luma_of(c));
        c = saturate(c + grain_at(px, s.finish.y, s.seed.x) * s.finish.x * 0.35 * sqrt(l * (1.0 - l)));
    }
    if s.finish.z > 0.0 {
        // Half a step each way: the mean stays as it is, and black and white stay black and white.
        c += (vec3f(weave(px), weave(px + 47.0), weave(px + 113.0)) - 0.5) * 0.98 / 255.0;
    }
    if s.seed.y != 0u { return vec4f(to_linear(saturate(c)), 1.0); }
    if s.step.w > 0.0 { return vec4f(min(c, vec3f(alpha)), alpha); }
    return vec4f(c, select(luma_of(c), 1.0, s.finish.w > 0.0));
}
