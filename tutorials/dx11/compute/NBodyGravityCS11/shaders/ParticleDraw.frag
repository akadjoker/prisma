#version 450

layout(set = 1, binding = 0) uniform sampler2D g_txDiffuse;

layout(location = 0) in vec2 vTex;
layout(location = 1) in vec4 vColor;

layout(location = 0) out vec4 oColor;

void main()
{
    oColor = texture(g_txDiffuse, vTex) * vColor;
}
