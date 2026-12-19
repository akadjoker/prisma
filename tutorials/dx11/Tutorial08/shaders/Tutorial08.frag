#version 450

layout(location = 0) in vec2 vTex;

layout(set = 0, binding = 0, std140) uniform cbChangesEveryFrame
{
    mat4 WorldViewProj;
    mat4 World;
    vec4 vMeshColor;
};

layout(set = 1, binding = 0) uniform sampler2D txDiffuse;

layout(location = 0) out vec4 oColor;

void main()
{
    oColor = texture(txDiffuse, vTex) * vMeshColor;
}
