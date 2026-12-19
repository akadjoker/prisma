#version 450

layout(location = 0) in vec4 vDiffuse;
layout(location = 1) in vec2 vTex;

layout(set = 1, binding = 0) uniform sampler2D txDiffuse;

layout(location = 0) out vec4 oColor;

void main()
{
    vec4 outputColor = texture(txDiffuse, vTex) * vDiffuse;
    outputColor.a = 1.0;
    oColor = outputColor;
}
