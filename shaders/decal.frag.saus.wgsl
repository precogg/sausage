// Paints what the scene's depth says is inside the box. The picture lies on the box's xz plane, its top toward -z.
#include "vfx"

@each_view @slot(0) var depth: texture_depth_2d;
@slot(1) var tex: texture_2d<f32>;
@slot(1) var tex_smp: sampler;

fn seen(px: vec2i) -> vec3f {
    return world_at(vec2f(px) + 0.5, metres_ahead(textureLoad(depth, px, 0)));
}

// Of the two neighbours on an axis, the nearer one is on the same surface. Outside of the pane there is none.
fn slope(here: vec3f, px: vec2i, to: vec2i) -> vec3f {
    if any(px + to >= vec2i(lens.pane.xy + lens.pane.zw)) {
        return here - seen(px - to);
    }
    if any(px - to < vec2i(lens.pane.xy)) || any(px - to < vec2i(0)) {
        return seen(px + to) - here;
    }
    let on = seen(px + to) - here;
    let back = here - seen(px - to);
    return select(back, on, dot(on, on) < dot(back, back));
}

@fragment fn main(
    @location(0) @interpolate(flat) pos: vec3f, @location(1) @interpolate(flat) rot: vec4f, @location(2) @interpolate(flat) half_size: vec3f,
    @location(3) @interpolate(flat) corners: vec4f, @location(4) @interpolate(flat) tint: vec4f,
    @location(5) @interpolate(flat) normal_fade: f32, @location(6) @interpolate(flat) blend: u32, @builtin(position) clip: vec4f,
) -> @location(0) vec4f {
    let px = vec2i(clip.xy);
    let raw = textureLoad(depth, px, 0);
    let here = world_at(vec2f(px) + 0.5, metres_ahead(raw));
    let at = rotate(vec4f(-rot.xyz, rot.w), here - pos) / (2.0 * half_size);
    // The sky has no surface to paint on.
    if raw <= 0.0 || any(abs(at) > vec3f(0.5)) {
        discard;
    }

    let n = normalize(cross(slope(here, px, vec2i(0, 1)), slope(here, px, vec2i(1, 0))));
    // On a surface that is steeper to the box than `normal_fade` the picture would be a smear.
    let facing = abs(dot(n, rotate(rot, vec3f(0.0, 1.0, 0.0))));
    // It thins out toward the top and bottom of the box, so that no hard line shows where a slope leaves it.
    let fade = smoothstep(normal_fade, min(normal_fade + 0.25, 1.001), facing) * saturate((0.5 - abs(at.y)) * 10.0);

    // The gradients would jump at the edges of things, so the level is that of a flat floor.
    let uv = mix(corners.xy, corners.zw, at.xz + 0.5);
    return blended(textureSampleLevel(tex, tex_smp, uv, 0.0), vec4f(tint.rgb, tint.a * fade), blend);
}
