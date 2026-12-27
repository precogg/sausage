// Makes sky_map from two small copies of the panorama. It is drawn once for each panorama, so it takes its time: no random
// samples, and so no noise.
#include "sky_map"
#include "sky_panorama"

@slot(0) var fine: texture_2d<f32>;   // 512x256
@slot(0) var fine_smp: sampler;
@slot(1) var coarse: texture_2d<f32>; // 128x64
@slot(1) var coarse_smp: sampler;

const PI: f32 = 3.14159265;
const COLUMNS = 128;
const ROWS = 64;
const RINGS = 16;
const SPOKES = 24;

// The light on a matte surface that faces n, of one half of the sky. Both halves together are 1 for a white sky.
fn matte(n: vec3f, below: bool) -> vec3f {
    var light = vec3f(0.0);
    var all = 0.0;
    for (var y = 0; y < ROWS; y++) {
        let down = (f32(y) + 0.5) / f32(ROWS) * PI;
        let here = (y >= ROWS / 2) == below;
        for (var x = 0; x < COLUMNS; x++) {
            let turn = ((f32(x) + 0.5) / f32(COLUMNS) - 0.5) * 2.0 * PI;
            let dir = vec3f(sin(turn) * sin(down), cos(down), -cos(turn) * sin(down));
            let weight = max(dot(n, dir), 0.0) * sin(down);
            if weight > 0.0 {
                all += weight;
                if here {
                    light += weight * textureLoad(coarse, vec2i(x, y), 0).rgb;
                }
            }
        }
    }
    return light / all;
}

// What a surface of that roughness mirrors, seen from straight ahead: the highlight of GGX, in rings that carry equal parts of
// it. A sample that stands for a wide angle comes from the coarse copy.
fn blurred(n: vec3f, roughness: f32) -> vec3f {
    let a = roughness * roughness;
    let side = normalize(cross(n, select(vec3f(0.0, 1.0, 0.0), vec3f(1.0, 0.0, 0.0), abs(n.y) > 0.9)));
    let top = cross(n, side);
    var light = vec3f(0.0);
    var all = 0.0;
    for (var i = 0; i < RINGS; i++) {
        let part = (f32(i) + 0.5) / f32(RINGS);
        let c2 = (1.0 - part) / (1.0 + (a * a - 1.0) * part); // the cosine of the half angle, squared
        let ahead = 2.0 * c2 - 1.0;
        if ahead <= 0.0 {
            break;
        }
        let across = sqrt(max(1.0 - ahead * ahead, 0.0));
        let d = c2 * (a * a - 1.0) + 1.0;
        let density = a * a / (4.0 * PI * d * d);
        let angle = sqrt(1.0 / (density * f32(RINGS * SPOKES)));
        let level = saturate(log2(angle * 256.0 / PI) * 0.5);
        for (var k = 0; k < SPOKES; k++) {
            let turn = (f32(k) + fract(f32(i) * 0.618034)) / f32(SPOKES) * 2.0 * PI;
            let uv = panorama_uv(n * ahead + (side * cos(turn) + top * sin(turn)) * across);
            let near = textureSampleLevel(fine, fine_smp, panorama_inside(uv, 0.5 / 256.0), 0.0).rgb;
            let wide = textureSampleLevel(coarse, coarse_smp, panorama_inside(uv, 0.5 / 64.0), 0.0).rgb;
            light += ahead * mix(near, wide, level);
            all += ahead;
        }
    }
    return light / all;
}

#include "screen_in"

@fragment fn main(screen: ScreenIn) -> @location(0) vec4f {
    let at = screen.at;
    var tiles = SKY_TILES;
    for (var i = 0u; i < 7u; i++) {
        let t = tiles[i];
        let inside = at.xy - t.xy;
        if any(inside < vec2f(0.0)) || any(inside >= vec2f(t.z)) {
            continue;
        }
        let n = sky_folded((inside - 1.0) / (t.z - 2.0));
        if i >= SKY_ABOVE {
            return vec4f(matte(n, i == SKY_BELOW), 1.0);
        }
        if i > 0u {
            return vec4f(blurred(n, f32(i) / SKY_BLURS), 1.0);
        }
        return vec4f(textureSampleLevel(fine, fine_smp, panorama_inside(panorama_uv(n), 0.5 / 256.0), 0.0).rgb, 1.0);
    }
    return vec4f(0.0, 0.0, 0.0, 1.0);
}
