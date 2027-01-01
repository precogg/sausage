// What the decal and particle passes share, in both stages. `push_lens` in packages/render/src/pass_vfx.blood writes it.
#include "common"
#include "vfx_blend"

struct Lens {
    @each_view view_proj: mat4x4f,
    @each_view eye: vec4f,
    @each_view right: vec4f, // as in frame.part.saus.wgsl
    @each_view up: vec4f,
    @each_view ahead: vec4f, // length 1
    pane: vec4f,  // x, y, width and height, px
    range: vec4f, // near, far
}

@slot(0) var<uniform> lens: Lens;

// How far ahead of the camera, along `ahead`, something of that depth is: 1 is the near plane, 0 the far one.
fn metres_ahead(depth: f32) -> f32 {
    return lens.range.x * lens.range.y / (lens.range.x + depth * (lens.range.y - lens.range.x));
}

fn world_at(px: vec2f, metres: f32) -> vec3f {
    let at = (px - lens.pane.xy) / lens.pane.zw * 2.0 - 1.0;
    return lens.eye.xyz + (lens.ahead.xyz + lens.right.xyz * (at.x + lens.right.w) - lens.up.xyz * (at.y - lens.up.w)) * metres;
}
