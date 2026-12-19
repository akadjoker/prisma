// Ported from DirectX SDK Samples FinalPass.hlsl (MIT, Microsoft)
#version 450

layout(set = 0, binding = 0, std140) uniform cbPS
{
    vec4 g_param;
};

layout(set = 1, binding = 0) uniform sampler2D tex;
layout(set = 2, binding = 1, std430) readonly buffer LumBlock
{
    float lum[];
};
layout(set = 1, binding = 2) uniform sampler2D bloom;

const float MIDDLE_GRAY = 0.72f;
const float LUM_WHITE = 1.5f;

layout(location = 0) in vec2 Tex;

layout(location = 0) out vec4 oColor;

void main()
{
    vec4 vColor = texture(tex, Tex);
    float fLum = lum[0] * g_param.x;
    vec3 vBloom = texture(bloom, Tex).rgb;

    vColor.rgb *= MIDDLE_GRAY / (fLum + 0.001f);
    vColor.rgb *= (1.0f + vColor.rgb / LUM_WHITE);
    vColor.rgb /= (1.0f + vColor.rgb);

    vColor.rgb += 0.6f * vBloom;
    vColor.a = 1.0f;

    oColor = vColor;
}
