#version 450

layout(location = 0) in vec3 Pos;
layout(location = 1) in vec3 Norm;
layout(location = 2) in vec2 Tex;

layout(set = 0, binding = 0, std140) uniform cbNeverChanges
{
    vec3 vLightDir;
};

layout(set = 0, binding = 1, std140) uniform cbChangesEveryFrame
{
    mat4 WorldViewProj;
    mat4 World;
    float Puffiness;
};

layout(location = 0) out vec4 vDiffuse;
layout(location = 1) out vec2 vTex;

void main()
{
    vec3 position = Pos;
    position += Norm * Puffiness;

    gl_Position = vec4(position, 1.0) * WorldViewProj;
    vec3 vNormalWorldSpace = normalize(Norm * mat3(World));

    float fLighting = clamp(dot(vNormalWorldSpace, vLightDir), 0.0, 1.0);
    vDiffuse = vec4(vec3(fLighting), 1.0);

    vTex = Tex;
}
