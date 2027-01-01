// How much ambient light a place gets, and whether something small right before it keeps the sun away, from depth alone.
//
// The ambient part cuts the half of all directions over the surface into slices, as GTAO does (Jimenez 2016). In each, what
// stands around takes an arc away. The arcs are kept as 32 bits, each worth the same share of the light, so that light also comes
// through behind a thin thing (Therrien 2023). Each pixel of a 4x4 square has its own slices, and occlusion_blur joins them.
#include "pane"
#include "occlusion_pack"
#include "occlusion_step"

const PI: f32 = 3.14159265;

// In the space of the camera: x right, y up, z ahead, in metres.
struct Spot {
    pos: vec3f,
    n: vec3f,
    lean: vec2f, // how the depth of the surface goes on from pixel to pixel
}

// One over the distance ahead. It goes evenly along a flat surface on the screen, as depth does.
fn over_metres(depth: f32) -> f32 {
    return (frame.eye.w + depth * (frame.ahead.w - frame.eye.w)) / (frame.eye.w * frame.ahead.w);
}

fn reach_of_view() -> vec2f {
    return vec2f(length(frame.right.xyz), length(frame.up.xyz));
}

fn at_depth(px: vec2f, depth: f32) -> vec3f {
    let flat = (pane_uv(px) * 2.0 - 1.0 - straight_ahead()) * reach_of_view() * vec2f(1.0, -1.0);
    return vec3f(flat, 1.0) / over_metres(depth);
}

fn in_pane(px: vec2i) -> bool {
    let start = vec2i(max(frame.viewport.zw, vec2f(0.0)));
    let to = min(vec2i(frame.viewport.zw + frame.viewport.xy), vec2i(textureDimensions(depth_map)));
    return all(px >= start) && all(px < to);
}

// Of the two sides, the surface goes on to the one where two pixels in a row point back at this one.
fn lean_along(px: vec2i, to: vec2i, here: f32) -> f32 {
    var best = vec2f(0.0, 1e9);
    for (var side = -1; side <= 1; side += 2) {
        let one = px + to * side;
        if !in_pane(one) {
            continue;
        }
        let a = depth_at(one);
        var off = abs(a - here);
        if in_pane(one + to * side) {
            off = abs(2.0 * a - depth_at(one + to * side) - here);
        }
        if off < best.y {
            best = vec2f((a - here) * f32(side), off);
        }
    }
    return best.x;
}

fn spot_at(px: vec2i, depth: f32) -> Spot {
    let lean = vec2f(lean_along(px, vec2i(1, 0), depth), lean_along(px, vec2i(0, 1), depth));
    let pos = at_depth(vec2f(px) + 0.5, depth);
    let slope = lean * (frame.ahead.w - frame.eye.w) / (frame.eye.w * frame.ahead.w) * frame.viewport.xy * 0.5 / reach_of_view() * vec2f(1.0, -1.0);
    let flat = pos.xy / pos.z;
    return Spot(pos, -normalize(vec3f(slope, 1.0 / pos.z - dot(flat, slope))), lean);
}

// The light from the middle of a slice to the angle h, where the surface looks along the angle n.
fn arc(h: f32, n: f32) -> f32 {
    return 0.25 * (cos(n) - cos(2.0 * h - n) + 2.0 * h * sin(n));
}

fn ambient_arrives(s: Spot, px: vec2i, tile: vec2i) -> f32 {
    let px_per_metre = frame.viewport.y * 0.5 / reach_of_view().y / s.pos.z;
    // Closer than this it would read all over the picture. What is left out there is only the wide, faint part.
    let wide = min(how.radius * px_per_metre, frame.viewport.y * 0.25);
    let fade = saturate(how.radius * px_per_metre - 1.0) * step(s.pos.z, how.fade_to);
    if fade <= 0.0 {
        return 1.0;
    }
    let turn = f32(((tile.x + tile.y) & 3) * 4 + (tile.x & 3)) / 16.0;
    let begin = (f32((tile.y - tile.x) & 3) + 0.5) / 4.0;
    let v = -normalize(s.pos);
    let slices = i32(how.slices);
    let steps = i32(how.steps);
    var free = 0.0;
    var most = 0.0;
    for (var i = 0; i < slices; i++) {
        let angle = (f32(i) + turn) * PI / how.slices;
        let go = vec2f(cos(angle), sin(angle));
        let flat = vec3f(go.x, -go.y, 0.0);
        let out = flat - v * dot(flat, v);
        let axis = normalize(cross(out, v));
        let within = s.n - axis * dot(s.n, axis);
        let long = max(length(within), 1e-5);
        let n = sign(dot(out, within)) * acos(clamp(dot(within, v) / long, -1.0, 1.0));
        let below = arc(n - PI * 0.5, n);
        let whole = below + arc(n + PI * 0.5, n);
        var taken = 0u;
        for (var k = 0; k < steps * 2; k++) {
            let side = select(-1.0, 1.0, (k & 1) == 0);
            let far = (f32(k >> 1u) + begin) / how.steps;
            let place = vec2f(px) + 0.5 + go * side * (1.0 + far * far * wide);
            let texel = vec2i(floor(place));
            if !in_pane(texel) {
                continue;
            }
            let there = depth_at(texel);
            if there <= 0.0 {
                continue;
            }
            // The depth is that of the texel's middle. Moved on along this surface, a flat one stays exactly flat.
            let at = at_depth(place, max(there + dot(s.lean, place - vec2f(texel) - 0.5), there * 0.5));
            let to = at - s.pos;
            let len = length(to);
            let counts = saturate((how.radius - len) / (how.radius * 0.6));
            if counts <= 0.0 {
                continue;
            }
            let behind = to + normalize(at) * how.thickness;
            let front = acos(clamp(dot(to, v) / len, -1.0, 1.0));
            let back = acos(clamp(dot(behind, v) / length(behind), -1.0, 1.0));
            // What is almost too far off counts from the ground up.
            let ends = side * vec2f(back - max(back - front, 0.0) * counts, back);
            let h = clamp(vec2f(min(ends.x, ends.y), max(ends.x, ends.y)), vec2f(n - PI * 0.5), vec2f(n + PI * 0.5));
            let u = saturate((below + sign(h) * vec2f(arc(h.x, n), arc(h.y, n))) / whole);
            let bits = vec2u(round(u * 32.0));
            if bits.y > bits.x {
                taken |= (0xffffffffu >> (32u - (bits.y - bits.x))) << bits.x;
            }
        }
        free += long * whole * (1.0 - f32(countOneBits(taken)) / 32.0);
        most += long * whole;
    }
    return mix(1.0, free / max(most, 1e-5), fade);
}

fn sun_arrives(s: Spot, px: vec2i, tile: vec2i) -> f32 {
    let sun = frame.sun_dir.xyz;
    let to_sun = vec3f(dot(sun, frame.right.xyz) / reach_of_view().x, dot(sun, frame.up.xyz) / reach_of_view().y, dot(sun, frame.ahead.xyz));
    if dot(s.n, to_sun) <= 0.0 {
        return 1.0;
    }
    let pixel = s.pos.z * reach_of_view().y * 2.0 / frame.viewport.y;
    let start = s.pos + s.n * pixel * 0.5;
    var long = how.contact;
    if start.z + to_sun.z * long < frame.eye.w * 1.1 {
        long = (frame.eye.w * 1.1 - start.z) / to_sun.z;
    }
    let to = start + to_sun * long;
    let half_pane = vec2f(0.5, -0.5) / reach_of_view();
    let middle = 0.5 + 0.5 * straight_ahead();
    let a = vec3f((start.xy / start.z * half_pane + middle) * frame.viewport.xy + frame.viewport.zw, 1.0 / start.z);
    let b = vec3f((to.xy / to.z * half_pane + middle) * frame.viewport.xy + frame.viewport.zw, 1.0 / to.z);
    let on_screen = length(b.xy - a.xy);
    let fade = saturate((how.contact / pixel - 3.0) / 6.0);
    if fade <= 0.0 || on_screen < 1.0 {
        return 1.0;
    }
    // The 16 of a square, each as far from its neighbours as can be.
    let odd = vec2i(tile.x ^ tile.y, tile.y);
    let begin = (f32(((odd.x & 1) << 3u) | ((odd.y & 1) << 2u) | (odd.x & 2) | ((odd.y >> 1u) & 1)) + 0.5) / 16.0;
    var dark = 0.0;
    for (var k = 0.0; k < how.contact_steps; k += 1.0) {
        let t = (k + begin) / how.contact_steps;
        let at = mix(a, b, t);
        let texel = vec2i(floor(at.xy));
        if all(texel == px) || !in_pane(texel) {
            continue;
        }
        let depth = depth_at(texel);
        let there = at_depth(vec2f(texel) + 0.5, depth);
        let ahead = 1.0 / at.z - there.z;
        // In front of the ray, but not by more than a thing is deep, and standing out of the surface that this place is on.
        if depth > 0.0 && ahead > 0.0 && ahead < long * 0.5 + pixel * 2.0 && dot(there - s.pos, s.n) > pixel * 0.5 + 0.004 {
            dark = max(dark, 1.0 - t * t);
        }
    }
    return 1.0 - dark * fade;
}

#include "screen_in"

@fragment fn main(screen: ScreenIn) -> @location(0) vec4f {
    let at = screen.at;
    let tile = vec2i(at.xy);
    let px = tile * i32(how.texel);
    let depth = depth_at(px);
    if depth <= 0.0 {
        return vec4f(1.0);
    }
    let s = spot_at(px, depth);
    var out = vec2f(1.0);
    if how.slices > 0.0 {
        out.x = ambient_arrives(s, px, tile);
    }
    if how.contact > 0.0 {
        out.y = sun_arrives(s, px, tile);
    }
    return vec4f(out, pack_metres(s.pos.z));
}
