// What a mesh hands to its surface shader.
struct Surface {
    float3 world : TEXCOORD0;
    float3 normal : TEXCOORD1; // interpolated: normalize it
    float2 uv : TEXCOORD2;
    float2 uv2 : TEXCOORD3;
    nointerpolation uint4 inst : TEXCOORD4;   // DrawMesh.inst_0..3
    nointerpolation float4 param : TEXCOORD5; // DrawMesh.param_0..3
};
