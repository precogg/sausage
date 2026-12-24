// The sky as a picture.
#include "sky_color"
#include "fog"
#include "sky_panorama"

@slot(0) var panorama: texture_2d<f32>;
@slot(0) var panorama_smp: sampler;

@fragment fn main(@builtin(position) at: vec4f) -> @location(0) vec4f {
    let ray = ray_through(pane_uv(at.xy));
    let dir = normalize(ray);
    // The level comes from the angle of a pixel. By the uv, which jumps where the sides meet, there would be a line.
    let angle = 2.0 * length(frame.up.xyz) / frame.viewport.y / dot(ray, ray);
    let rows = f32(textureDimensions(panorama).y);
    let level = max(log2(angle * rows / 3.14159265), 0.0);
    let uv = panorama_inside(panorama_uv(sky_turned(dir)), min(0.5 * exp2(ceil(level)) / rows, 0.5));
    let color = textureSampleLevel(panorama, panorama_smp, uv, level).rgb;
    return vec4f(sky_fogged(sky_hazed(color * frame.sky_ground.w, dir.y, 1.0), dir), 1.0);
}
