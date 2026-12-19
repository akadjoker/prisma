// Ported from DirectX SDK Samples PSApproach.hlsl (MIT, Microsoft)
#version 450

layout(set = 1, binding = 0) uniform sampler2D s0;
layout(set = 1, binding = 1) uniform sampler2D s1;
layout(set = 1, binding = 2) uniform sampler2D s2;

const float MIDDLE_GRAY = 0.72f;
const float LUM_WHITE = 1.5f;

layout(location = 0) in vec2 Tex;

layout(location = 0) out vec4 oColor;

void main()
{
    vec4 vColor = texture(s0, Tex);
    vec4 vLum = texture(s1, vec2(0, 0));
    vec3 vBloom = texture(s2, Tex).rgb;

    vColor.rgb *= MIDDLE_GRAY / (vLum.r + 0.001f);
    vColor.rgb *= (1.0f + vColor.rgb / LUM_WHITE);
    vColor.rgb /= (1.0f + vColor.rgb);

    vColor.rgb += 0.6f * vBloom;
    vColor.a = 1.0f;

    oColor = vColor;
}
