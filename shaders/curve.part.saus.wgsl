// Curves from the light of a scene to that of a display, both linear. pass_post.blood has the same in Blood, for tests and tools.

// Hable's, with the numbers and the bias of Godot 4. `white` is 1 over what the curve makes of the white point.
fn filmic(c: vec3f, white: f32) -> vec3f {
    return ((c * (0.88 * c + 0.06) + 0.002) / (c * (0.88 * c + 0.6) + 0.06) - 0.01 / 0.3) * white;
}

// Khronos PBR Neutral.
fn neutral(color: vec3f) -> vec3f {
    let begin = 0.8 - 0.04;
    let low = min(color.r, min(color.g, color.b));
    let c = color - select(0.04, low - 6.25 * low * low, low < 0.08);
    let peak = max(c.r, max(c.g, c.b));
    if peak < begin {
        return c;
    }
    let d = 1.0 - begin;
    let top = 1.0 - d * d / (peak + d - begin);
    return mix(c * top / peak, vec3f(top), 1.0 - 1.0 / (0.15 * (peak - top) + 1.0));
}

// Blender's, by Troy Sobotka and Eary Chow, as Godot 4.4 fits it. Its plain look is flat, so this has a little of "Punchy".
fn agx(color: vec3f) -> vec3f {
    let inset = mat3x3f(
        vec3f(0.544908136766, 0.140440058840, 0.088827411852),
        vec3f(0.373779459598, 0.754109598640, 0.178877124650),
        vec3f(0.081384976686, 0.105433585369, 0.732249999570),
    );
    let outset = mat3x3f(
        vec3f(1.964550960273, -0.299322433909, -0.164368338061),
        vec3f(-0.855858451178, 1.326451074150, -0.238224640689),
        vec3f(-0.108867108268, -0.027084020984, 1.402665347143),
    );
    let x = saturate((log2(inset * max(color, vec3f(2e-10))) + 12.4739311883324) / 16.5);
    let x2 = x * x;
    let x4 = x2 * x2;
    var c = 0.021 * x + 4.0111 * x2 - 25.682 * x2 * x + 70.359 * x4 - 74.778 * x4 * x + 27.069 * x4 * x2;
    c = pow(max(c, vec3f(0.0)), vec3f(1.15));
    c = max(mix(vec3f(dot(c, vec3f(0.2126, 0.7152, 0.0722))), c, 1.3), vec3f(0.0));
    return outset * pow(c, vec3f(2.4));
}

// Stephen Hill's fit of the ACES transforms, as Godot has it.
fn aces(color: vec3f, white: f32) -> vec3f {
    let to_rrt = mat3x3f(vec3f(0.59719, 0.07600, 0.02840), vec3f(0.35458, 0.90834, 0.13383), vec3f(0.04823, 0.01566, 0.83777));
    let from_odt = mat3x3f(vec3f(1.60475, -0.10208, -0.00327), vec3f(-0.53108, 1.10813, -0.07276), vec3f(-0.07367, -0.00605, 1.07602));
    let c = to_rrt * color * 1.8;
    return from_odt * ((c * (c + 0.0245786) - 0.000090537) / (c * (0.983729 * c + 0.432951) + 0.238081)) * white;
}

fn curve(kind: f32, white: f32, c: vec3f) -> vec3f {
    switch i32(kind) {
        case 1: { return filmic(c, white); }
        case 2: { return neutral(c); }
        case 3: { return agx(c); }
        case 4: { return aces(c, white); }
        default: { return c; }
    }
}
