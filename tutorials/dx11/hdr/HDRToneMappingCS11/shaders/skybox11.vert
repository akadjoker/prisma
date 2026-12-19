// Ported from DirectX SDK Samples skybox11.hlsl (MIT, Microsoft)
#version 450

layout(set = 0, binding = 0, std140) uniform cbPerObject
{
    mat4 g_mWorldViewProjection;
};

layout(location = 0) in vec4 Pos;

layout(location = 0) out vec3 Tex;

void main()
{
    gl_Position = Pos;
    Tex = normalize(Pos * g_mWorldViewProjection).xyz;
}
