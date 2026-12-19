#version 450

layout(location = 0) in vec3 vNorm;
layout(location = 1) in vec2 vTex;
layout(location = 2) in vec3 vViewR;

layout(set = 0, binding = 0, std140) uniform cbConstant
{
    vec3 vLightDir;
};

layout(set = 1, binding = 0) uniform sampler2D g_txDiffuse;
layout(set = 1, binding = 1) uniform samplerCube g_txEnvMap;

layout(location = 0) out vec4 oColor;

void main()
{
    float fLighting = clamp(dot(vNorm, vLightDir), 0.0, 1.0);

    vec4 cReflect = texture(g_txEnvMap, vViewR);

    vec4 cDiffuse = texture(g_txDiffuse, vTex) * fLighting;

    vec4 cTotal = cDiffuse + cReflect;
    cTotal.a = 1.0;
    oColor = cTotal;
}
