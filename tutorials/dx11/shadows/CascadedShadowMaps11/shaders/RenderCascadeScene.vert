// Ported from DirectX SDK Samples RenderCascadeScene.hlsl (MIT, Microsoft)
#version 450

layout(set = 0, binding = 0, std140) uniform cbAllShadowData
{
    mat4 m_mWorldViewProjection;
    mat4 m_mWorld;
    mat4 m_mWorldView;
    mat4 m_mShadow;
    vec4 m_vCascadeOffset[8];
    vec4 m_vCascadeScale[8];
    int m_nCascadeLevels;
    int m_iVisualizeCascades;
    int m_iPCFBlurForLoopStart;
    int m_iPCFBlurForLoopEnd;
    float m_fMinBorderPadding;
    float m_fMaxBorderPadding;
    float m_fShadowBiasFromGUI;
    float m_fShadowPartitionSize;
    float m_fCascadeBlendArea;
    float m_fTexelSize;
    float m_fNativeTexelSizeInX;
    float m_fPaddingForCB3;
    vec4 m_fCascadeFrustumsEyeSpaceDepthsFloat[2];
    vec4 m_fCascadeFrustumsEyeSpaceDepthsFloat4[8];
    vec3 m_vLightDir;
    float m_fPaddingCB4;
};

layout(location = 0) in vec3 vPosition;
layout(location = 1) in vec3 vNormal;
layout(location = 2) in vec2 vTexcoord;

layout(location = 0) out vec3 oNormal;
layout(location = 1) out vec2 oTexcoord;
layout(location = 2) out vec4 oTexShadow;
layout(location = 3) out vec4 oInterpPos;
layout(location = 4) out float oDepth;

void main()
{
    gl_Position = vec4(vPosition, 1.0) * m_mWorldViewProjection;
    oNormal = vNormal * mat3(m_mWorld);
    oTexcoord = vTexcoord;
    oInterpPos = vec4(vPosition, 1.0);
    oDepth = (vec4(vPosition, 1.0) * m_mWorldView).z;

    oTexShadow = vec4(vPosition, 1.0) * m_mShadow;
}
