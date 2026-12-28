// A distance in two channels of 8 bits, each step 0.03% farther than the last.
#include "frame"

const PACK_FROM: f32 = 0.01;
const PACK_SPAN: f32 = 27.0; // powers of two

fn pack_metres(metres: f32) -> vec2f {
    let x = round(saturate(log2(max(metres, PACK_FROM) / PACK_FROM) / PACK_SPAN) * 65535.0);
    let high = floor(x / 256.0);
    return vec2f(high, x - high * 256.0) / 255.0;
}

fn unpack_metres(c: vec2f) -> f32 {
    let b = round(c * 255.0);
    return PACK_FROM * exp2((b.x * 256.0 + b.y) / 65535.0 * PACK_SPAN);
}
