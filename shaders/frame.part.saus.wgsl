// Pushed once per pass to uniform slot 0 of both stages. push_view in packages/render/src/view.blood writes it.
#include "common"

struct Frame {
    view_proj: mat4x4f,
    sun_view_proj: mat4x4f,
    eye: vec4f,       // xyz: camera position
    viewport: vec4f,  // xy: size of the pane in px
    sun_dir: vec4f,   // xyz: toward the sun; w: shadow normal offset (m)
    sun_color: vec4f, // rgb: linear, times energy; w: one shadow texel in uv
    ambient: vec4f,   // rgb: linear, times energy
    sky: vec4f,       // rgb: linear background, faintly reflected by every surface
}

@slot(0) var<uniform> frame: Frame;
