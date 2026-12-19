// Ported from DirectX SDK Samples PSApproach.hlsl (MIT, Microsoft)
#version 450

layout(set = 1, binding = 0) uniform sampler2D s0;

const vec4 LUM_VECTOR = vec4(.299, .587, .114, 0);

layout(location = 0) in vec2 Tex;

layout(location = 0) out vec4 oColor;

void main()
{
    vec4 vColor = vec4(0.0f);
    float fAvg = 0.0f;

    vColor = textureOffset(s0, Tex, ivec2(-1, -1));
    fAvg += dot(vColor, LUM_VECTOR);
    vColor = textureOffset(s0, Tex, ivec2(0, -1));
    fAvg += dot(vColor, LUM_VECTOR);
    vColor = textureOffset(s0, Tex, ivec2(-1, 0));
    fAvg += dot(vColor, LUM_VECTOR);
    vColor = textureOffset(s0, Tex, ivec2(0, 0));
    fAvg += dot(vColor, LUM_VECTOR);

    fAvg /= 4;

    oColor = vec4(fAvg, fAvg, fAvg, 1.0f);
}
