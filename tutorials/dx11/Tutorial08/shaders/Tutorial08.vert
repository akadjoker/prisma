#version 450

layout(location = 0) in vec3 Pos;
layout(location = 1) in vec2 Tex;

layout(set = 0, binding = 0, std140) uniform cbChangesEveryFrame
{
    mat4 WorldViewProj;
    mat4 World;
    vec4 vMeshColor;
};

layout(location = 0) out vec2 vTex;

void main()
{
    gl_Position = vec4(Pos, 1.0) * WorldViewProj;
    vTex = Tex;
}
