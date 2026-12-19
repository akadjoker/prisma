// Ported from DirectX SDK Samples RenderVarianceShadow.hlsl (MIT, Microsoft)
#version 450

layout(location = 0) in vec3 vPosition;

layout(set = 0, binding = 0, std140) uniform cbPerObject
{
    mat4 g_mWorldViewProjection;
};

void main()
{
    gl_Position = vec4(vPosition, 1.0) * g_mWorldViewProjection;
}
