// A quad for each platform.DrawParticle that faces the camera, or lies along its velocity as the camera sees it.
#define VERTEX
#include "vfx.hlsli"
#include "particle_io.hlsli"

struct Particle {
    float4 place : TEXCOORD0; // xyz, and how wide it is
    float4 motion : TEXCOORD1; // velocity, and the turn in radians
    float4 color : TEXCOORD2;
    float4 uv : TEXCOORD3;
    uint blend : TEXCOORD4;
    uint flags : TEXCOORD5;
};

static const uint STRETCHED = 1;
static const uint SOFT_DEPTH = 2;
// A stretched one is as long as the way it goes in this many seconds, and never shorter than wide, nor longer than MOST widths.
static const float STREAK_SECONDS = 0.05;
static const float MOST = 12.0;

F main(Particle p, uint id : SV_VertexID) {
    static const float2 CORNERS[6] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 0 }, { 1, 1 }, { 0, 1 } };
    float2 corner = CORNERS[id];
    float2 c = (corner - 0.5) * float2(1, -1);
    float3 x = normalize(right.xyz);
    float3 y = normalize(up.xyz);
    float size = p.place.w;
    float length_m = size;
    float3 to_eye = eye.xyz - p.place.xyz;
    float3 across = cross(p.motion.xyz, to_eye);
    if ((p.flags & STRETCHED) && dot(across, across) > 1e-10 * dot(to_eye, to_eye)) {
        // The top of the picture goes first.
        x = normalize(across);
        y = normalize(cross(to_eye, x));
        length_m = clamp(dot(p.motion.xyz, y) * STREAK_SECONDS, size, size * MOST);
    } else {
        float s = sin(p.motion.w), k = cos(p.motion.w);
        c = float2(c.x * k - c.y * s, c.x * s + c.y * k);
    }
    float3 world = p.place.xyz + x * c.x * size + y * c.y * length_m;
    F o;
    o.uv = lerp(p.uv.xy, p.uv.zw, corner);
    o.color = float4(to_linear(p.color.rgb), p.color.a);
    o.how = uint2(p.blend, p.flags & SOFT_DEPTH);
    o.clip = mul(view_proj, float4(world, 1));
    o.metres = o.clip.w;
    return o;
}
