#version 450

layout(location = 0) in vec3 vNorm;
layout(location = 1) in vec2 vTex;

layout(set = 0, binding = 0, std140) uniform cbConstant
{
    vec3 vLightDir;
};

layout(set = 1, binding = 0) uniform sampler2D g_txDiffuse;

layout(location = 0) out vec4 oColor;

void main()
{
    float fLighting = clamp(dot(vNorm, vLightDir), 0.0, 1.0);
    vec4 outputColor = texture(g_txDiffuse, vTex) * fLighting;
    outputColor.a = 1.0;
    oColor = outputColor;
}
