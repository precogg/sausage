// What the decal and particle passes share, in both stages. `push_lens` in packages/render/src/pass_vfx.blood writes it.
#include "common"

struct Lens {
    view_proj: mat4x4f,
    eye: vec4f,
    right: vec4f, // xyz: at one metre ahead, from the middle of the pane to its right edge
    up: vec4f,    // the same, to its top edge
    ahead: vec4f, // length 1
    pane: vec4f,  // x, y, width and height, px
    range: vec4f, // near, far, and the depth (m) over which soft particles fade
}

@slot(0) var<uniform> lens: Lens;

// How far ahead of the camera, along `ahead`, something of that depth is.
fn metres_ahead(depth: f32) -> f32 {
    return lens.range.x * lens.range.y / (lens.range.y - depth * (lens.range.y - lens.range.x));
}

fn world_at(px: vec2f, metres: f32) -> vec3f {
    let at = (px - lens.pane.xy) / lens.pane.zw * 2.0 - 1.0;
    return lens.eye.xyz + (lens.ahead.xyz + lens.right.xyz * at.x - lens.up.xyz * at.y) * metres;
}

// `platform.VfxBlend`, all with one blend state: the result is premultiplied, and adds light where its alpha is 0.
fn blended(texel: vec4f, color: vec4f, blend: u32) -> vec4f {
    let rgb = texel.rgb * color.rgb * color.a * select(1.0, texel.a, blend != 1u);
    return vec4f(rgb, select(texel.a * color.a, 0.0, blend == 2u));
}
