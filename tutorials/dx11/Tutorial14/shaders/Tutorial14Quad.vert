#version 450

layout(location = 0) in vec4 Pos;
layout(location = 1) in vec2 Tex;

layout(set = 0, binding = 1, std140) uniform cbChangesEveryFrame
{
    mat4 World;
    mat4 View;
    mat4 Projection;
};

layout(location = 0) out vec2 vTex;

void main()
{
    vec4 position = Pos * World;
    position = position * View;
    gl_Position = position * Projection;
    vTex = Tex;
}
