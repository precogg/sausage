// One UI quad per instance (platform.UiQuad), in pixels from the top left.
cbuffer Screen : register(b0, space1) {
    float2 screen_px;
};

struct Quad {
    float4 rect : TEXCOORD0; // x, y, w, h
    float4 fill : TEXCOORD1;
    float4 border : TEXCOORD2;
    float2 shape : TEXCOORD3; // border width, corner radius
};
struct F {
    float2 local : TEXCOORD0; // px from the centre
    float2 uv : TEXCOORD1;
    nointerpolation float2 half_size : TEXCOORD2;
    nointerpolation float4 fill : TEXCOORD3;
    nointerpolation float4 border : TEXCOORD4;
    nointerpolation float2 shape : TEXCOORD5;
    float4 clip : SV_Position;
};

F main(Quad q, uint id : SV_VertexID) {
    static const float2 CORNERS[6] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 0 }, { 1, 1 }, { 0, 1 } };
    F o;
    o.uv = CORNERS[id];
    o.half_size = q.rect.zw * 0.5;
    o.local = (o.uv - 0.5) * q.rect.zw;
    o.fill = q.fill;
    o.border = q.border;
    o.shape = float2(q.border.a > 0.0 ? q.shape.x : 0.0, clamp(q.shape.y, 0.0, min(o.half_size.x, o.half_size.y)));
    float2 ndc = (q.rect.xy + o.uv * q.rect.zw) / screen_px * 2.0 - 1.0;
    o.clip = float4(ndc.x, -ndc.y, 0, 1);
    return o;
}
