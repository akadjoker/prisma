// Ported from DirectX SDK Samples PSApproach.hlsl (MIT, Microsoft)
#version 450

layout(set = 1, binding = 0) uniform sampler2D s0;

layout(location = 0) in vec2 Tex;

layout(location = 0) out vec4 oColor;

void main()
{
    float fAvg = 0.0f;
    vec4 vColor;

    vColor = textureOffset(s0, Tex, ivec2(-1, -1));
    fAvg += vColor.r;
    vColor = textureOffset(s0, Tex, ivec2(0, -1));
    fAvg += vColor.r;
    vColor = textureOffset(s0, Tex, ivec2(1, -1));
    fAvg += vColor.r;
    vColor = textureOffset(s0, Tex, ivec2(-1, 0));
    fAvg += vColor.r;
    vColor = textureOffset(s0, Tex, ivec2(0, 0));
    fAvg += vColor.r;
    vColor = textureOffset(s0, Tex, ivec2(1, 0));
    fAvg += vColor.r;
    vColor = textureOffset(s0, Tex, ivec2(-1, 1));
    fAvg += vColor.r;
    vColor = textureOffset(s0, Tex, ivec2(0, 1));
    fAvg += vColor.r;
    vColor = textureOffset(s0, Tex, ivec2(1, 1));
    fAvg += vColor.r;

    fAvg /= 9;

    oColor = vec4(fAvg, fAvg, fAvg, 1.0f);
}
