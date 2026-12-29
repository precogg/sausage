// One quad per platform.UiQuad2: the box where its transform puts it, with room for what is drawn around it.
struct Screen {
    size_px: vec2f,
}

@slot(0) var<uniform> screen: Screen;

struct Quad {
    @location(0) rect: vec4f,  // x, y, w, h
    @location(1) axes: vec4f,  // where a step to the right goes, and one down
    @location(2) place: vec4f, // of the origin; then the width of the border, and how much of that is outside
    @location(3) cell: vec4f,
    @location(4) fill: vec4f,
    @location(5) border: vec4f,
    @location(6) shadow: vec4f,
    @location(7) more: vec4f,  // corner radius; the shadow's way to the right and down, and how much it grows
}
struct Out {
    // As UiFrag in ui_io.part.saus.wgsl, which cannot be a field here.
    @location(0) local: vec2f,
    @location(1) corner: vec2f,
    @location(2) uv: vec2f,
    @location(3) color: vec4f,
    @location(4) @interpolate(flat) cell: vec4f,
    @location(5) @interpolate(flat) half_size: vec2f,
    @location(6) @interpolate(flat) border: vec4f,
    @location(7) @interpolate(flat) shadow: vec4f,
    @location(8) @interpolate(flat) shape: vec4f,
    @location(9) @interpolate(flat) shadow_at: vec3f,
    @builtin(position) clip: vec4f,
}

const CORNERS = array<vec2f, 6>(vec2f(0, 0), vec2f(1, 0), vec2f(1, 1), vec2f(0, 0), vec2f(1, 1), vec2f(0, 1));

@vertex fn main(q: Quad, @builtin(vertex_index) id: u32) -> Out {
    let half_size = q.rect.zw * 0.5;
    let right = q.axes.xy;
    let down = q.axes.zw;
    let area = abs(right.x * down.y - right.y * down.x);
    // Without a size, or pressed flat, it is a point.
    let there = half_size.x > 0.0 && half_size.y > 0.0 && area > 1e-9;
    // Px of the screen to one of the box, across its left and right side, and across the other two.
    let scale = vec2f(area) / max(vec2f(length(down), length(right)), vec2f(1e-9));

    let has_border = q.border.a > 0.0 && q.place.z > 0.0;
    let outside = select(0.0, q.place.w, has_border);
    let radius = clamp(q.more.x, 0.0, max(min(half_size.x, half_size.y), 0.0));
    // A square box that stands straight keeps the hard edges of a UiQuad, so neighbours that share one leave no seam. One
    // thinner than a pixel would come and go with its place.
    let size = length(right) + length(down);
    let straight = abs(right.y) + abs(down.x) < size * 1e-5 || abs(right.x) + abs(down.y) < size * 1e-5;
    let soft = radius > 0.0 || !straight || any(q.rect.zw * scale < vec2f(1.0));

    var low = -half_size - outside;
    var high = half_size + outside;
    if q.shadow.a > 0.0 {
        low = min(low, q.more.yz - half_size - q.more.w);
        high = max(high, q.more.yz + half_size + q.more.w);
    }
    let room = select(vec2f(0.0), 1.0 / max(scale, vec2f(1e-9)), soft);
    low -= room;
    high += room;

    let local = select(vec2f(0.0), mix(low, high, CORNERS[id]), there);
    let corner = local / max(q.rect.zw, vec2f(1e-9)) + 0.5;
    let at = q.rect.xy + half_size + local;
    let ndc = (right * at.x + down * at.y + q.place.xy) / screen.size_px * 2.0 - 1.0;
    return Out(
        local, corner, mix(q.cell.xy, q.cell.zw, corner), q.fill, q.cell, half_size, q.border, q.shadow,
        vec4f(select(0.0, q.place.z, has_border), radius, outside, select(0.0, 1.0, soft)), q.more.yzw,
        vec4f(select(vec2f(0.0), vec2f(ndc.x, -ndc.y), there), 0.0, 1.0),
    );
}
