// Joins the 4x4 pixels that occlusion_find looked from in different ways, first along one axis and then along the other. Only
// what lies on the same surface counts, so edges stay.
#include "frame"
#include "occlusion_pack"
#include "occlusion_step"

@slot(0) var found: texture_2d<f32>;

#include "screen_in"

@fragment fn main(screen: ScreenIn) -> @location(0) vec4f {
    let at = screen.at;
    let px = vec2i(at.xy);
    let along = vec2i(how.along);
    let low = vec2i(ceil(floor(max(frame.viewport.zw, vec2f(0.0))) / how.texel));
    let high = min(vec2i(ceil(floor(frame.viewport.zw + frame.viewport.xy) / how.texel)), vec2i(textureDimensions(found))) - 1;
    var s: array<vec4f, 7>;
    var near: array<f32, 7>; // one over the distance, which is even along a flat surface
    for (var i = 0; i < 7; i++) {
        s[i] = textureLoad(found, clamp(px + along * (i - 3), low, high), 0);
        near[i] = 1.0 / unpack_metres(s[i].zw);
    }
    let here = near[3];
    let a = here - near[2];
    let b = near[4] - here;
    let lean = select(b, a, abs(a) < abs(b));
    var sum = vec3f(0.0);
    for (var i = 0; i < 7; i++) {
        // 1 2 3 4 3 2 1: each of the four that look in different ways counts the same.
        let part = f32(4 - abs(i - 3));
        let off = abs(near[i] - here - lean * f32(i - 3));
        let same = saturate(2.0 - off / (here * 0.01 + abs(lean) * 0.5));
        sum += vec3f(s[i].xy, 1.0) * (part * same);
    }
    var out = sum.xy / sum.z;
    if how.along.y > 0.5 {
        let fade = 1.0 - smoothstep(how.fade_from, how.fade_to, 1.0 / here);
        out.x = saturate(1.0 - how.amount * fade * (1.0 - pow(saturate(out.x), how.power)));
    }
    return vec4f(out, s[3].zw);
}
