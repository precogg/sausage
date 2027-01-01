// A small copy of a panorama in which every texel is the mean of all it covers. A panorama may have come without mipmaps, and
// a sun of a few texels must not get lost or flicker.
#include "sky_panorama"

@slot(0) var picture: texture_2d<f32>;
@slot(0) var picture_smp: sampler;

struct Copy {
    size: vec4f, // xy: of the copy, in texels
}

@slot(0) var<uniform> copy: Copy;

#include "screen_in"

@fragment fn main(screen: ScreenIn) -> @location(0) vec4f {
    let at = screen.at;
    let size = vec2f(textureDimensions(picture));
    // Each sample is the mean of two by two.
    let taps = vec2u(ceil(max(size / copy.size.xy, vec2f(1.0)) * 0.5));
    var sum = vec3f(0.0);
    for (var y = 0u; y < taps.y; y++) {
        for (var x = 0u; x < taps.x; x++) {
            let uv = (floor(at.xy) + (vec2f(f32(x), f32(y)) + 0.5) / vec2f(taps)) / copy.size.xy;
            sum += textureSampleLevel(picture, picture_smp, panorama_inside(uv, 0.5 / size.y), 0.0).rgb;
        }
    }
    return vec4f(sum / f32(taps.x * taps.y), 1.0);
}
