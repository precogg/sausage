// The MaterialDesc. The flags are as the renderer took them: with MAT_ADDITIVE never MAT_TRANSPARENT too, and with either
// always MAT_NO_OUTLINE and MAT_NO_SHADOW.
struct Material {
    p: vec4f, // p0..p3
    q: vec4f, // p4..p7
    r: vec4f, // p8..p11
    flags: u32,
    pad_bounds: f32,
    default_finish: u32,
    alpha_cutoff: f32,
}

const MAT_TRANSPARENT: u32 = 0x400u;
const MAT_ADDITIVE: u32 = 0x800u;
const MAT_DOUBLE_SIDED: u32 = 0x1000u;
const MAT_ALPHA_TEST: u32 = 0x8000u;
const MAT_GAME: u32 = 0x10000u; // this bit and those above are yours

// Pass the length of the world-space displacement before clamping. Blue to yellow, then red outside the bound.
fn displacement_heat(metres: f32, limit: f32) -> vec3f {
    if metres > limit { return vec3f(1.0, 0.0, 0.0); }
    return mix(vec3f(0.0, 0.2, 1.0), vec3f(1.0, 1.0, 0.0), metres / max(limit, 1e-20));
}

// Only the explicit standard finish stores a base-color factor in r.
fn base_factor(m: Material) -> vec4f {
    return select(vec4f(1.0), m.r, (m.flags & 0x6000u) == 0x2000u);
}
