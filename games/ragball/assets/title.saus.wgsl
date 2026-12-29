// The big words: lighter at the top, a band of light that runs over them now and then, a thick rim and a hard shadow.
#include "text_fx"

@fragment fn main(g: TextGlyph) -> @location(0) vec4f {
    if batch.is_picture != 0u { return plain(g); }
    let d = edge_px(g);
    let reach = batch.range_px * 0.5 * screen_scale(g);
    let rim = max(reach * 0.55, 1.0);
    let y = saturate(g.glyph_uv.y);
    var fill = mix(mix(g.color.rgb, vec3f(1.0), 0.55), g.color.rgb * 0.82, smoothstep(0.25, 0.62, y));
    let sweep = fract(g.time * 0.45) * 3.0 - 0.5 - (f32(g.glyph_index) + g.glyph_uv.x) * 0.14 + y * 0.06;
    fill += vec3f(0.75) * exp(-sweep * sweep * 90.0);
    var result = paint(min(fill, vec3f(1.0)), g.color.a * saturate(d + 0.5));
    let ink = vec3f(0.035, 0.045, 0.10);
    result = over(result, paint(ink, g.color.a * saturate(d + rim + 0.5)));
    let px = (dpdx(g.atlas_uv) + dpdy(g.atlas_uv)) * min(reach * 0.7, 9.0);
    return over(result, paint(ink, 0.55 * g.color.a * saturate(edge_px_at(g, -px) + rim * 0.6 + 0.5)));
}
