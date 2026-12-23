// A rounded, bordered, optionally textured quad. Colours are sRGB and stay so: the target holds display values.
// The output is premultiplied, so a translucent fill never shows through its border.
#include "common"

struct Batch {
    tex_is_linear: u32, // the sampler already decoded sRGB
}

@slot(0) var<uniform> batch: Batch;
@slot(0) var tex: texture_2d<f32>;
@slot(0) var tex_smp: sampler;

@fragment fn main(
    @location(0) local: vec2f, @location(1) uv: vec2f, @location(2) @interpolate(flat) half_size: vec2f,
    @location(3) @interpolate(flat) fill_color: vec4f, @location(4) @interpolate(flat) border: vec4f,
    @location(5) @interpolate(flat) shape: vec2f,
) -> @location(0) vec4f {
    var t = textureSample(tex, tex_smp, uv);
    if batch.tex_is_linear != 0u {
        t = vec4f(to_srgb(t.rgb), t.a);
    }
    let fill = fill_color * t;

    let radius = shape.y;
    let q = abs(local) - half_size + radius;
    let edge = length(max(q, vec2f(0.0))) + min(max(q.x, q.y), 0.0) - radius; // px outside the shape
    let in_border = select(0.0, saturate(edge + shape.x + 0.5), shape.x > 0.0);
    let color = mix(vec4f(fill.rgb * fill.a, fill.a), vec4f(border.rgb * border.a, border.a), in_border);
    // Square quads keep the rasteriser's hard edge, so neighbours that share one leave no seam.
    return color * select(1.0, saturate(0.5 - edge), radius > 0.0);
}
