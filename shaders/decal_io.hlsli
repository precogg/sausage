struct F {
    nointerpolation float3 pos : TEXCOORD0;
    nointerpolation float4 rot : TEXCOORD1;
    nointerpolation float3 half_size : TEXCOORD2;
    nointerpolation float4 uv : TEXCOORD3;
    nointerpolation float4 color : TEXCOORD4;
    nointerpolation float normal_fade : TEXCOORD5;
    nointerpolation uint blend : TEXCOORD6;
    float4 clip : SV_Position;
};
