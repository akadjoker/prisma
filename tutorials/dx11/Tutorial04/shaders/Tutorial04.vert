#version 450

layout(location = 0) in vec3 Pos;
layout(location = 1) in vec4 Color;

layout(set = 0, binding = 0, std140) uniform ConstantBuffer
{
    mat4 World;
    mat4 View;
    mat4 Projection;
};

layout(location = 0) out vec4 vColor;

void main()
{
    vec4 position = vec4(Pos, 1.0) * World;
    position = position * View;
    gl_Position = position * Projection;
    vColor = Color;
}
