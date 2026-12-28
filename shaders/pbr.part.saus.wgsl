// Metallic-roughness shading. Light colours here are calibrated for unit white Lambertian
// reflectance, so the pi in the incident radiance cancels the BRDF's 1/pi.
#include "surface"

fn unit_or(a: vec3f, fallback: vec3f) -> vec3f {
    let d = dot(a, a);
    return select(fallback, a * inverseSqrt(max(d, 1e-20)), d > 1e-20);
}

// Recover a tangent frame from UV0, including mirrored islands. A collapsed UV
// triangle has no tangent space. Use the geometric normal there.
fn mapped_normal(s: Surface, n: vec3f, rgb: vec3f, scale: f32) -> vec3f {
    let x = dpdx(s.world);
    let y = dpdy(s.world);
    let u = dpdx(s.uv);
    let v = dpdy(s.uv);
    let det = u.x * v.y - v.x * u.y;
    let tangent = (x * v.y - y * u.y) * sign(det);
    let t = unit_or(tangent - n * dot(n, tangent), vec3f(0.0));
    let b = cross(n, t);
    let handed = sign(dot(b, (y * u.x - x * v.x) * sign(det)));
    let local = rgb * 2.0 - 1.0;
    let mapped = unit_or(n * local.z + scale * (t * local.x + b * handed * local.y), n);
    return select(mapped, n, scale == 0.0 || handed == 0.0);
}

struct Finish {
    n: vec3f,
    v: vec3f,
    nv: f32,
    diffuse: vec3f,
    f0: vec3f,
    a2: f32,
}

// GGX distribution, height-correlated Smith visibility and Schlick Fresnel.
fn direct_light(m: Finish, l: vec3f, specular: f32) -> vec3f {
    let nl = saturate(dot(m.n, l));
    let h = unit_or(l + m.v, m.n);
    let nh = saturate(dot(m.n, h));
    let d = (1.0 - nh * nh) + nh * nh * m.a2;
    let distribution = m.a2 / (d * d);
    let gv = nl * sqrt(m.nv * m.nv * (1.0 - m.a2) + m.a2);
    let gl = m.nv * sqrt(nl * nl * (1.0 - m.a2) + m.a2);
    let visibility = 0.5 / max(gv + gl, 1e-6);
    let f = mix(m.f0, vec3f(1.0), pow(1.0 - saturate(dot(h, m.v)), 5.0));
    return nl * ((1.0 - f) * m.diffuse + f * (distribution * visibility * specular));
}

fn standard_light(s: Surface, base: vec3f, orm: vec3f, normal: vec3f, factors: vec2f, strength: f32) -> vec3f {
    let geometric = unit_or(s.normal, vec3f(0.0, 1.0, 0.0));
    let mapped = mapped_normal(s, geometric, normal, factors.y);
    let n = select(-mapped, mapped, s.front);
    let v = unit_or(frame.eye.xyz - s.world, n);
    let rough = clamp((1.0 - material.p.x) * orm.g, 0.06, 1.0);
    let metal = factors.x * orm.b;
    let a = rough * rough;
    let m = Finish(n, v, saturate(dot(n, v)), base * (1.0 - metal), mix(vec3f(0.04), base, metal), a * a);
    let occ = occlusion_at(s.world);
    let sun = sun_visible(s.world, select(-geometric, geometric, s.front)) * occ.y;
    var color = direct_light(m, frame.sun_dir.xyz, 1.0) * frame.sun_color.rgb * sun;
    for (var i = 0u; i < frame.lamp_count.x; i++) {
        let ray = lamp_ray(i, s.world);
        if ray.amount > 0.0 && dot(n, ray.to) > 0.0 {
            var amount = ray.amount;
            if i < frame.lamp_count.y {
                amount *= lamp_visible(i, s.world, n);
            }
            color += direct_light(m, ray.to, frame.lamps[i].shape.y) * frame.lamps[i].color.rgb * amount;
        }
    }
    // Approximate the integrated specular response of the prefiltered sky.
    let r = rough * vec4f(-1.0, -0.0275, -0.572, 0.022) + vec4f(1.0, 0.0425, 1.04, -0.04);
    let fit = min(r.x * r.x, exp2(-9.28 * m.nv)) * r.x + r.y;
    let ab = vec2f(-1.04, 1.04) * fit + r.zw;
    let f = saturate(m.f0 * ab.x + ab.y);
    let sky = sky_reflection(reflect(-v, n), rough);
    let ao = occ.x * mix(1.0, orm.r, strength);
    return color + ao * ((1.0 - f) * m.diffuse * ambient_light(n) + f * sky);
}
