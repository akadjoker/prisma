// Ported from DirectX SDK Samples PSApproach.hlsl (MIT, Microsoft)
#version 450

layout(set = 0, binding = 0, std140) uniform cb0
{
    vec2 g_avSampleOffsets[15];
    vec4 g_avSampleWeights[15];
};

layout(set = 1, binding = 0) uniform sampler2D s0;

layout(location = 0) in vec2 Tex;

layout(location = 0) out vec4 oColor;

void main()
{
    vec4 vSample = vec4(0.0f);
    vec4 vColor = vec4(0.0f);
    vec2 vSamplePosition;

    for (int iSample = 0; iSample < 15; iSample++)
    {
        vSamplePosition = Tex + g_avSampleOffsets[iSample];
        vColor = texture(s0, vSamplePosition);

        vSample += g_avSampleWeights[iSample] * vColor;
    }

    oColor = vSample;
}
