// Reading what draw_bloom and draw_shafts made, which is smaller than the scene. Each pane has whole texels of its own there,
// so that a pane that begins on an odd pixel never shares one with its neighbour. small_area in
// packages/render/src/pass_lens.blood gives the same numbers.

// The edges a pane has in a texture of `small` pixels, if they are at `edge` in the scene's `whole` ones.
fn lens_edge(edge: vec2f, small: vec2f, whole: vec2f) -> vec2f {
    return floor(edge * small / whole + 0.49);
}

// Where to sample it for a place `px` in the scene, such as @builtin(position). `pane` is the pane's place in the scene: x, y, width
// and height. It never reads from another pane.
fn lens_uv(px: vec2f, pane: vec4f, small: vec2f, whole: vec2f) -> vec2f {
    let low = clamp(floor(pane.xy), vec2f(0.0), whole);
    let high = clamp(floor(pane.xy + pane.zw), low + 1.0, whole);
    let from_ = min(lens_edge(low, small, whole), small - 1.0);
    let to = max(lens_edge(high, small, whole), from_ + 1.0);
    let at = mix(from_, to, saturate((px - low) / (high - low)));
    return clamp(at, from_ + 0.5, to - 0.5) / small;
}
