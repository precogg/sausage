struct F {
    float2 uv : TEXCOORD0;
    float4 clip : SV_Position;
};

F main(uint id : SV_VertexID) {
    F o;
    o.uv = float2((id << 1) & 2, id & 2);
    o.clip = float4(o.uv.x * 2 - 1, 1 - o.uv.y * 2, 0, 1);
    return o;
}
