// What lights a surface beside the sun, for lighting.part.saus.wgsl: the ambient light and the sky.
#include "frame"
#include "sky_color"
#include "sky_map"

// The sky as a light, and as blurred pictures: sky_light.frag.saus.wgsl makes it from a panorama.
@slot(6) var sky_map: texture_2d<f32>;
@slot(6) var sky_smp: sampler;

fn sky_square(tile: u32, dir: vec3f) -> vec3f {
    return textureSampleLevel(sky_map, sky_smp, sky_map_uv(tile, dir), 0.0).rgb;
}

fn ambient_light(n: vec3f) -> vec3f {
    if frame.ambient.w <= 0.0 {
        return frame.ambient.rgb;
    }
    let below = frame.sky_more.z;
    var light = vec3f(0.0);
    if frame.sky_zenith.w == SKY_PANORAMA {
        let dir = sky_turned(n);
        light = sky_square(SKY_ABOVE, dir) + below * sky_square(SKY_BELOW, dir);
    } else {
        light = gradient_light(n.y, below);
    }
    return mix(frame.ambient.rgb, light * frame.sky_ground.w, frame.ambient.w);
}

// Of the sky in a direction, for shiny surfaces. roughness: 0 is a mirror, 1 is matte.
fn sky_reflection(dir: vec3f, roughness: f32) -> vec3f {
    let wide = min(length(fwidth(dir)), 2.0);
    if frame.sky_more.w <= 0.0 {
        return vec3f(0.0);
    }
    // A small or strongly bent mirror sees much of the sky in one pixel, which only a blurred copy holds without flicker.
    let rough = saturate(max(roughness, sqrt(wide * 0.5)));
    var color = frame.sky.rgb;
    if frame.sky_zenith.w == SKY_PANORAMA {
        let turned = sky_turned(dir);
        let at = rough * SKY_BLURS;
        let sharper = u32(min(at, SKY_BLURS - 1.0));
        color = mix(sky_square(sharper, turned), sky_square(sharper + 1u, turned), at - f32(sharper));
    } else if frame.sky_zenith.w == SKY_GRADIENT {
        color = mix(gradient_color(dir.y), gradient_light(dir.y, 1.0), rough);
    }
    return sky_hazed(color * frame.sky_ground.w, dir.y, 1.0 - rough) * frame.sky_more.w;
}
