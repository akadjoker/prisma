#version 450

layout(location = 0) in vec4 Pos;
layout(location = 1) in vec2 Tex;

layout(location = 0) out vec2 vTex;

void main()
{
    gl_Position = Pos;
    vTex = Tex;
}
