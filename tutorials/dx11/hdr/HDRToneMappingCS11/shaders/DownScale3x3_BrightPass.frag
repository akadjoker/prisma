// Ported from DirectX SDK Samples PSApproach.hlsl (MIT, Microsoft)
#version 450

layout(set = 1, binding = 0) uniform sampler2D s0;
layout(set = 1, binding = 1) uniform sampler2D s1;

const float MIDDLE_GRAY = 0.72f;
const float LUM_WHITE = 1.5f;
const float BRIGHT_THRESHOLD = 0.5f;

layout(location = 0) in vec2 Tex;

layout(location = 0) out vec4 oColor;

void main()
{
    vec3 vColor = vec3(0.0f);
    vec4 vLum = texture(s1, vec2(0, 0));
    float fLum = vLum.r;

    vColor = texture(s0, Tex).rgb;

    vColor = max(vec3(0.0f), vColor - BRIGHT_THRESHOLD);
    vColor *= MIDDLE_GRAY / (fLum + 0.001f);
    vColor *= (1.0f + vColor / LUM_WHITE);
    vColor /= (1.0f + vColor);

    oColor = vec4(vColor, 1.0f);
}
