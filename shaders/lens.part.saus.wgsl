// For the passes of packages/render/src/pass_lens.blood. Each fills an area of its target from an area of a texture, and both show
// the same pane, whatever their sizes. What an area is to another texture's is worked out by the place in the pane, 0 to 1.

struct Lens {
    from_: vec4f, // x, y, width and height of the pane in the texture that is read, in its texels
    to: vec4f,    // the same in the target
    @each_view a: vec4f, // what else a pass needs
    b: vec4f,
    c: vec4f,
}

@slot(0) var<uniform> lens: Lens;

fn in_pane(at: vec4f) -> vec2f { return (at.xy - lens.to.xy) / lens.to.zw; }

// Where in a texture's area a place of the pane is. It stays half a texel off the edge, so that no filter reads a neighbour.
fn inside(p: vec2f, area: vec4f) -> vec2f { return clamp(p, area.xy + 0.5, area.xy + area.zw - 0.5); }

fn load_at(p: vec2f, area: vec4f) -> vec2i { return vec2i(clamp(floor(p), area.xy, area.xy + area.zw - 1.0)); }

// A comparison with what is no number is false. A pixel that is endlessly bright would fill the pane.
fn safe(c: vec3f) -> vec3f { return select(vec3f(0.0), min(c, vec3f(4000.0)), c > vec3f(0.0)); }

// Smooths between a light and what is dark beside it as the display will show them. Without it the edge of a light is a staircase.
fn squeezed(c: vec3f) -> vec3f { return c / (1.0 + max(c.r, max(c.g, c.b))); }
fn stretched(c: vec3f) -> vec3f { return c / max(1.0 - max(c.r, max(c.g, c.b)), 2e-4); }

fn luma(c: vec3f) -> f32 { return dot(c, vec3f(0.2126, 0.7152, 0.0722)); }
