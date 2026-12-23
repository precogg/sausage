// A cooked mesh vertex and the platform.DrawMesh it is drawn with, laid out in packages/render/src/pipelines.blood.
#define VERTEX
#include "frame.hlsli"

cbuffer Draw : register(b1, UNIFORM_SPACE) {
    uint skinned; // 0: the mesh has no joints
};

// Every skinned figure's joints this frame, as rows of 3x4 matrices (platform.JointMatrix).
StructuredBuffer<float4> joint_rows : register(t0, space0);

struct Vertex {
    float3 pos : TEXCOORD0;
    float3 normal : TEXCOORD1;
    float2 uv : TEXCOORD2;  // base colour
    float2 uv2 : TEXCOORD3; // free for a game's own shader
    uint4 joints : TEXCOORD4;
    float4 weights : TEXCOORD5;
};
struct Instance {
    float3 pos : TEXCOORD6;
    float4 rot : TEXCOORD7;
    float scale : TEXCOORD8;
    uint first_joint : TEXCOORD9;
    uint4 inst : TEXCOORD10;
    float4 param : TEXCOORD11;
};

float3 place(Instance i, float3 p) {
    return i.pos + rotate(i.rot, p) * i.scale;
}

// Move a vertex from the bind pose to this frame's pose, still in model space.
void skin(inout Vertex v, Instance inst) {
    if (!skinned) return;
    float4 rows[3] = { (float4)0, (float4)0, (float4)0 };
    for (int i = 0; i < 4; i++) {
        uint at = (inst.first_joint + v.joints[i]) * 3;
        for (int r = 0; r < 3; r++) rows[r] += joint_rows[at + r] * v.weights[i];
    }
    float4 p = float4(v.pos, 1);
    float3 n = v.normal;
    v.pos = float3(dot(rows[0], p), dot(rows[1], p), dot(rows[2], p));
    v.normal = normalize(float3(dot(rows[0].xyz, n), dot(rows[1].xyz, n), dot(rows[2].xyz, n)));
}
