struct F {
    float2 uv : TEXCOORD0;
    float4 color : TEXCOORD1; // linear
    float metres : TEXCOORD2; // ahead of the camera
    nointerpolation uint2 how : TEXCOORD3; // platform.VfxBlend, and whether to fade near surfaces
    float4 clip : SV_Position;
};
