// Ported from DirectX SDK Samples FinalPass.hlsl (MIT, Microsoft)
#version 450

layout(location = 0) in vec4 Pos;
layout(location = 1) in vec2 Tex;

layout(location = 0) out vec2 oTex;

void main()
{
    gl_Position = Pos;
    oTex = Tex;
}
