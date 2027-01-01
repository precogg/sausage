// Joins the 4x4 pixels that occlusion_find looked from in different ways, first along one axis and then along the other. Only
// what lies on the same surface counts, so edges stay.
#include "frame"
#include "occlusion_pack"
#include "occlusion_step"

@each_view @slot(0) var found: texture_2d<f32>;

#include "screen_in"

@fragment fn main(screen: ScreenIn) -> @location(0) vec4f {
    let at = screen.at;
    let px = vec2i(at.xy);
    let along = vec2i(how.along);
    let low = vec2i(ceil(floor(max(frame.viewport.zw, vec2f(0.0))) / how.texel));
    let high = min(vec2i(ceil(floor(frame.viewport.zw + frame.viewport.xy) / how.texel)), vec2i(textureDimensions(found))) - 1;
    let s3 = textureLoad(found, clamp(px, low, high), 0);
    let s2 = textureLoad(found, clamp(px - along, low, high), 0);
    let s4 = textureLoad(found, clamp(px + along, low, high), 0);
    let here = 1.0 / unpack_metres(s3.zw);
    let near2 = 1.0 / unpack_metres(s2.zw);
    let near4 = 1.0 / unpack_metres(s4.zw);
    let a = here - near2;
    let b = near4 - here;
    let lean = select(b, a, abs(a) < abs(b));
    let inv_tol = 1.0 / (here * 0.01 + abs(lean) * 0.5);
    var sum = vec3f(s3.xy, 1.0) * 4.0;
    sum += vec3f(s2.xy, 1.0) * (3.0 * saturate(2.0 - abs(near2 - here + lean) * inv_tol));
    sum += vec3f(s4.xy, 1.0) * (3.0 * saturate(2.0 - abs(near4 - here - lean) * inv_tol));
    for (var k = 2; k <= 3; k++) {
        let part = f32(4 - k);
        let sn = textureLoad(found, clamp(px - along * k, low, high), 0);
        let sp = textureLoad(found, clamp(px + along * k, low, high), 0);
        let near_n = 1.0 / unpack_metres(sn.zw);
        let near_p = 1.0 / unpack_metres(sp.zw);
        sum += vec3f(sn.xy, 1.0) * (part * saturate(2.0 - abs(near_n - here + lean * f32(k)) * inv_tol));
        sum += vec3f(sp.xy, 1.0) * (part * saturate(2.0 - abs(near_p - here - lean * f32(k)) * inv_tol));
    }
    var out = sum.xy / sum.z;
    if how.along.y > 0.5 {
        let fade = 1.0 - smoothstep(how.fade_from, how.fade_to, 1.0 / here);
        out.x = saturate(1.0 - how.amount * fade * (1.0 - pow(saturate(out.x), how.power)));
    }
    return vec4f(out, s3.zw);
}
