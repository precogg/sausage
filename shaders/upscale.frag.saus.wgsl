// FidelityFX Super Resolution 1.0, first half (EASU): a larger picture whose kernel is stretched along the edges it finds.
// After ffx_fsr1.h, Copyright (c) 2021 Advanced Micro Devices, Inc., MIT license.
#include "post"

@slot(0) var<uniform> stage: Stage;
@each_view @slot(0) var image: texture_2d<f32>;
@slot(0) var smp: sampler;

struct Edge { dir: vec2f, len: f32 }

struct Kernel { dir: vec2f, len: vec2f, lobe: f32, clip: f32 }

fn texel(p: vec2f) -> vec3f {
    return textureLoad(image, vec2i(clamp(p + 0.5, stage.area.xy, stage.area.zw)), 0).rgb;
}

fn luma2(c: vec3f) -> f32 {
    return c.b * 0.5 + (c.r * 0.5 + c.g);
}

// How far it goes on one way instead of turning back, squared. Where nothing changes the difference is 0 too.
fn steady(low: f32, mid: f32, high: f32) -> f32 {
    let s = saturate(abs(high - low) / max(max(abs(high - mid), abs(mid - low)), 1e-6));
    return s * s;
}

//    a
//  b c d
//    e
fn edge_at(w: f32, a: f32, b: f32, c: f32, d: f32, e: f32) -> Edge {
    return Edge(vec2f(d - b, e - a) * w, (steady(b, c, d) + steady(a, c, e)) * w);
}

// Lanczos 2 without a sine, turned and stretched. Color times weight, and the weight.
fn tap(off: vec2f, k: Kernel, c: vec3f) -> vec4f {
    let v = vec2f(dot(off, k.dir), dot(off, vec2f(-k.dir.y, k.dir.x))) * k.len;
    let d2 = min(dot(v, v), k.clip);
    let b = 2.0 / 5.0 * d2 - 1.0;
    let a = k.lobe * d2 - 1.0;
    let w = (25.0 / 16.0 * b * b - (25.0 / 16.0 - 1.0)) * (a * a);
    return vec4f(c * w, w);
}

#include "screen_in"

@fragment fn main(screen: ScreenIn) -> @location(0) vec4f {
    let at = screen.at;
    let whole = at.xy * stage.step.xy - 0.5;
    let fp = floor(whole);
    let pp = whole - fp;
    //    b c
    //  e f g h
    //  i j k l
    //    n o
    let b = texel(fp + vec2f(0.0, -1.0));
    let c = texel(fp + vec2f(1.0, -1.0));
    let e = texel(fp + vec2f(-1.0, 0.0));
    let f = texel(fp);
    let g = texel(fp + vec2f(1.0, 0.0));
    let h = texel(fp + vec2f(2.0, 0.0));
    let i = texel(fp + vec2f(-1.0, 1.0));
    let j = texel(fp + vec2f(0.0, 1.0));
    let k = texel(fp + vec2f(1.0, 1.0));
    let l = texel(fp + vec2f(2.0, 1.0));
    let n = texel(fp + vec2f(0.0, 2.0));
    let o = texel(fp + vec2f(1.0, 2.0));
    let fl = luma2(f);
    let gl = luma2(g);
    let jl = luma2(j);
    let kl = luma2(k);
    let s = edge_at((1.0 - pp.x) * (1.0 - pp.y), luma2(b), luma2(e), fl, gl, jl);
    let t = edge_at(pp.x * (1.0 - pp.y), luma2(c), fl, gl, luma2(h), kl);
    let u = edge_at((1.0 - pp.x) * pp.y, fl, luma2(i), jl, kl, luma2(n));
    let v = edge_at(pp.x * pp.y, gl, jl, kl, luma2(l), luma2(o));
    var dir = s.dir + t.dir + u.dir + v.dir;
    let square = dot(dir, dir);
    if square < 1.0 / 32768.0 {
        dir = vec2f(1.0, 0.0);
    } else {
        dir = dir * inverseSqrt(square);
    }
    var len = (s.len + t.len + u.len + v.len) * 0.5;
    len = len * len;
    // From 1 for level and upright edges to the square root of 2 for slanted ones.
    let stretch = dot(dir, dir) / max(abs(dir.x), abs(dir.y));
    let lobe = 0.5 + ((1.0 / 4.0 - 0.04) - 0.5) * len;
    let kernel = Kernel(dir, vec2f(1.0 + (stretch - 1.0) * len, 1.0 - 0.5 * len), lobe, 1.0 / lobe);
    let sum = tap(vec2f(0.0, -1.0) - pp, kernel, b) + tap(vec2f(1.0, -1.0) - pp, kernel, c)
        + tap(vec2f(-1.0, 1.0) - pp, kernel, i) + tap(vec2f(0.0, 1.0) - pp, kernel, j)
        + tap(vec2f(0.0, 0.0) - pp, kernel, f) + tap(vec2f(-1.0, 0.0) - pp, kernel, e)
        + tap(vec2f(1.0, 1.0) - pp, kernel, k) + tap(vec2f(2.0, 1.0) - pp, kernel, l)
        + tap(vec2f(2.0, 0.0) - pp, kernel, h) + tap(vec2f(1.0, 0.0) - pp, kernel, g)
        + tap(vec2f(1.0, 2.0) - pp, kernel, o) + tap(vec2f(0.0, 2.0) - pp, kernel, n);
    let low = min(min(f, g), min(j, k));
    let high = max(max(f, g), max(j, k));
    var alpha = 1.0;
    if stage.step.w > 0.0 {
        let uv = clamp(whole + 0.5, stage.area.xy, stage.area.zw) / vec2f(textureDimensions(image));
        alpha = textureSampleLevel(image, smp, uv, 0.0).a;
    }
    return finished(stage, clamp(sum.rgb / sum.w, low, high), at.xy, alpha);
}
