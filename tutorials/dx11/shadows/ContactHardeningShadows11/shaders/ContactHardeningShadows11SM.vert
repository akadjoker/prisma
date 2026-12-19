// Ported from DirectX SDK Samples ContactHardeningShadows11.hlsl (MIT, Microsoft)
#version 450

layout(set = 0, binding = 0, std140) uniform cbConstants
{
    mat4 g_f4x4WorldViewProjection;
    mat4 g_f4x4WorldViewProjLight;
    vec4 g_vShadowMapDimensions;
    vec4 g_f4LightDir;
    float g_fSunWidth;
    float g_f3Padding0;
    float g_f3Padding1;
    float g_f3Padding2;
};

layout(location = 0) in vec3 f3Position;

void main()
{
    gl_Position = vec4(f3Position, 1.0f) * g_f4x4WorldViewProjLight;
}
