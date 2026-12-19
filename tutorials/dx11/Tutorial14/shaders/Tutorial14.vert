#version 450

layout(location = 0) in vec3 Pos;
layout(location = 1) in vec3 Norm;
layout(location = 2) in vec2 Tex;

layout(set = 0, binding = 1, std140) uniform cbChangesEveryFrame
{
    mat4 World;
    mat4 View;
    mat4 Projection;
};

layout(location = 0) out vec3 vNorm;
layout(location = 1) out vec2 vTex;

void main()
{
    vec4 position = vec4(Pos, 1.0) * World;
    position = position * View;
    gl_Position = position * Projection;
    vNorm = (vec4(Norm, 0.0) * World).xyz;
    vTex = Tex;
}
