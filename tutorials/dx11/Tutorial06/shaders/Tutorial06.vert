#version 450

layout(location = 0) in vec3 Pos;
layout(location = 1) in vec3 Norm;

layout(set = 0, binding = 0, std140) uniform ConstantBuffer
{
    mat4 World;
    mat4 View;
    mat4 Projection;
    vec4 vLightDir[2];
    vec4 vLightColor[2];
    vec4 vOutputColor;
};

layout(location = 0) out vec3 vNorm;

void main()
{
    vec4 position = vec4(Pos, 1.0) * World;
    position = position * View;
    gl_Position = position * Projection;
    vNorm = (vec4(Norm, 1.0) * World).xyz;
}
