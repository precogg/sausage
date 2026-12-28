// Three pictures below each other in bytes that can be read back, for packages/render/src/fights.blood: who is nearest and how many
// lie there, who the other one is, and the depth.
#include "screen_in"

@slot(0) var front: texture_depth_2d;
@slot(1) var nearest: texture_2d<f32>;
@slot(1) var nearest_smp: sampler;
@slot(2) var sums: texture_2d<f32>;
@slot(2) var sums_smp: sampler;

@fragment fn main(screen: ScreenIn) -> @location(0) vec4f {
    let size = vec2i(textureDimensions(front));
    let px = vec2i(screen.at.xy);
    let at = vec2i(px.x, px.y % size.y);
    let sum = textureLoad(sums, at, 0);
    let first = textureLoad(nearest, at, 0);
    switch px.y / size.y {
        case 0: { return vec4f(first.xy, min(sum.x, 255.0) / 255.0, 1.0); }
        case 1: {
            // Of two, the other is what is left of the sum. Of more nobody can tell.
            let other = select(vec2f(0.0), sum.yz - round(first.xy * 255.0), sum.x == 2.0);
            return vec4f(saturate(other / 255.0), 0.0, 1.0);
        }
        default: { return unpack4x8unorm(bitcast<u32>(textureLoad(front, at, 0))); }
    }
}
