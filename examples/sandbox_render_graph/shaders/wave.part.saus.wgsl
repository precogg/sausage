// The camera and the shock wave, for the vertex shaders of the scene pass.
struct Scene {
    eye: vec4f,     // w: width over height
    right: vec4f,   // w: tangent of half the vertical field of view
    up: vec4f,      // w: how far columns jump, 1 is normal
    forward: vec4f, // w: seconds
}

@slot(0) var<uniform> scene: Scene;

const PERIOD: f32 = 2.4;
const SPEED: f32 = 7.0;
const NEAR: f32 = 0.5;
const FAR: f32 = 80.0;

fn project(world: vec3f) -> vec4f {
    let v = world - scene.eye.xyz;
    let depth = dot(v, scene.forward.xyz);
    return vec4f(dot(v, scene.right.xyz) / (scene.right.w * scene.eye.w), dot(v, scene.up.xyz) / scene.right.w, FAR / (FAR - NEAR) * (depth - NEAR), depth);
}

// Every pulse starts somewhere else; the first in the middle.
fn origin(pulse: f32) -> vec2f {
    return select(4.5 * vec2f(cos(pulse * 2.4), sin(pulse * 2.4)), vec2f(0.0), pulse < 0.5);
}

fn latest_pulse() -> f32 { return floor(scene.forward.w / PERIOD); }

// x: how far up, y: how hot. Sums the two pulses that can still be felt.
fn disturb(at: vec2f) -> vec2f {
    var sum = vec2f(0.0);
    for (var i = 0; i < 2; i++) {
        let pulse = latest_pulse() - f32(i);
        if pulse < 0.0 { break; }
        let since = scene.forward.w - pulse * PERIOD - distance(at, origin(pulse)) / SPEED;
        if since <= 0.0 { continue; }
        sum += vec2f(1.9 * sin(since * 7.5) * exp(-since * 3.0), smoothstep(0.0, 0.12, since) * exp(-since * 2.0));
    }
    return vec2f(sum.x * scene.up.w, sum.y);
}
