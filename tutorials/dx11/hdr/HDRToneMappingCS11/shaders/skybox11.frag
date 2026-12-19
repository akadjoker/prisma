// Ported from DirectX SDK Samples skybox11.hlsl (MIT, Microsoft)
#version 450

layout(set = 1, binding = 0) uniform samplerCube g_EnvironmentTexture;

layout(location = 0) in vec3 Tex;

layout(location = 0) out vec4 oColor;

void main()
{
    vec4 color = texture(g_EnvironmentTexture, Tex);
    oColor = color;
}
