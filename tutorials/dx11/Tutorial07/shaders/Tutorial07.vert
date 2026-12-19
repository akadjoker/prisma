#version 450

layout(location = 0) in vec3 Pos;
layout(location = 1) in vec2 Tex;

layout(set = 0, binding = 0, std140) uniform cbNeverChanges
{
    mat4 View;
};

layout(set = 0, binding = 1, std140) uniform cbChangeOnResize
{
    mat4 Projection;
};

layout(set = 0, binding = 2, std140) uniform cbChangesEveryFrame
{
    mat4 World;
    vec4 vMeshColor;
};

layout(location = 0) out vec2 vTex;

void main()
{
    vec4 position = vec4(Pos, 1.0) * World;
    position = position * View;
    gl_Position = position * Projection;
    vTex = Tex;
}
