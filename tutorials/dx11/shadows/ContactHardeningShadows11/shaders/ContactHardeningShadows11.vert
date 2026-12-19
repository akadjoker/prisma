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
layout(location = 1) in vec3 f3Normal;
layout(location = 2) in vec2 f2TexCoord;

layout(location = 0) out vec4 oDiffuse;
layout(location = 1) out vec2 oTexCoord;
layout(location = 2) out vec4 oSMC;

void main()
{
    gl_Position = vec4(f3Position, 1.0f) * g_f4x4WorldViewProjection;

    vec3 f3NormalWorldSpace = normalize(f3Normal);

    vec3 f3LightDir = normalize(-g_f4LightDir.xyz);
    oDiffuse = vec4(vec3(clamp(dot(f3NormalWorldSpace, f3LightDir), 0.0, 1.0)), 1.0f);

    oTexCoord = f2TexCoord;

    oSMC = vec4(f3Position, 1) * g_f4x4WorldViewProjLight;
}
