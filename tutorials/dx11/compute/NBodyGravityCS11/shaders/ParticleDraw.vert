#version 450

layout(location = 0) in vec4 inColor;

struct PosVelo
{
    vec4 pos;
    vec4 velo;
};

layout(set = 2, binding = 0, std430) readonly buffer PosVeloBlock
{
    PosVelo g_bufPosVelo[];
};

layout(location = 0) out vec3 vPos;
layout(location = 1) out vec4 vColor;

void main()
{
    uint id = uint(gl_VertexIndex);

    vPos = g_bufPosVelo[id].pos.xyz;

    float mag = g_bufPosVelo[id].velo.w / 9.0;
    vColor = mix(vec4(1.0, 0.1, 0.1, 1.0), inColor, mag);
}
