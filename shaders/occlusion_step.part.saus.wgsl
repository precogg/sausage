// What the two passes of the occlusion share. packages/render/src/pass_occlusion.blood writes it.
struct Occluding {
    radius: f32,
    power: f32,
    amount: f32,
    thickness: f32, // how deep a thing is taken to be, of which only the front is known (m)
    fade_from: f32,
    fade_to: f32,
    texel: f32,     // px of the scene to a texel, along each side
    slices: f32,    // 0 for contact shadows alone
    steps: f32,     // to each side of a slice
    contact: f32,   // m, 0 for none
    contact_steps: f32,
    pad: f32,
    along: vec2f,   // which way the blur goes
}

@slot(1) var<uniform> how: Occluding;
