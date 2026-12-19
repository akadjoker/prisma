// Ported from DirectX SDK Samples RenderCascadeScene.hlsl (MIT, Microsoft)
#version 450

layout(constant_id = 0) const int CASCADE_COUNT_FLAG = 3;
layout(constant_id = 1) const int USE_DERIVATIVES_FOR_DEPTH_OFFSET_FLAG = 0;
layout(constant_id = 2) const int BLEND_BETWEEN_CASCADE_LAYERS_FLAG = 0;
layout(constant_id = 3) const int SELECT_CASCADE_BY_INTERVAL_FLAG = 0;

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

layout(set = 1, binding = 0) uniform sampler2D g_txDiffuse;
layout(set = 1, binding = 5) uniform sampler2DShadow g_txShadow;

layout(location = 0) in vec3 vNormal;
layout(location = 1) in vec2 vTexcoord;
layout(location = 2) in vec4 vTexShadow;
layout(location = 3) in vec4 vInterpPos;
layout(location = 4) in float vDepth;

layout(location = 0) out vec4 oColor;

const vec4 vCascadeColorsMultiplier[8] = vec4[8](
    vec4(1.5, 0.0, 0.0, 1.0),
    vec4(0.0, 1.5, 0.0, 1.0),
    vec4(0.0, 0.0, 5.5, 1.0),
    vec4(1.5, 0.0, 5.5, 1.0),
    vec4(1.5, 1.5, 0.0, 1.0),
    vec4(1.0, 1.0, 1.0, 1.0),
    vec4(0.0, 1.0, 5.5, 1.0),
    vec4(0.5, 3.5, 0.75, 1.0));

void ComputeCoordinatesTransform(in int iCascadeIndex,
                                 in vec4 InterpolatedPosition,
                                 inout vec4 vShadowTexCoord,
                                 inout vec4 vShadowTexCoordViewSpace)
{
    if (SELECT_CASCADE_BY_INTERVAL_FLAG != 0)
    {
        vShadowTexCoord = vShadowTexCoordViewSpace * m_vCascadeScale[iCascadeIndex];
        vShadowTexCoord += m_vCascadeOffset[iCascadeIndex];
    }

    vShadowTexCoord.x *= m_fShadowPartitionSize;
    vShadowTexCoord.x += (m_fShadowPartitionSize * float(iCascadeIndex));
}

void CalculateRightAndUpTexelDepthDeltas(in vec3 vShadowTexDDX,
                                         in vec3 vShadowTexDDY,
                                         out float fUpTextDepthWeight,
                                         out float fRightTextDepthWeight)
{
    mat2 matScreentoShadow = transpose(mat2(vShadowTexDDX.xy, vShadowTexDDY.xy));
    float fDeterminant = determinant(matScreentoShadow);

    float fInvDeterminant = 1.0 / fDeterminant;

    mat2 matShadowToScreen = transpose(mat2(
        matScreentoShadow[1][1] * fInvDeterminant, matScreentoShadow[1][0] * -fInvDeterminant,
        matScreentoShadow[0][1] * -fInvDeterminant, matScreentoShadow[0][0] * fInvDeterminant));

    vec2 vRightShadowTexelLocation = vec2(m_fTexelSize, 0.0);
    vec2 vUpShadowTexelLocation = vec2(0.0, m_fTexelSize);

    vec2 vRightTexelDepthRatio = vRightShadowTexelLocation * matShadowToScreen;
    vec2 vUpTexelDepthRatio = vUpShadowTexelLocation * matShadowToScreen;

    fUpTextDepthWeight =
        vUpTexelDepthRatio.x * vShadowTexDDX.z
        + vUpTexelDepthRatio.y * vShadowTexDDY.z;
    fRightTextDepthWeight =
        vRightTexelDepthRatio.x * vShadowTexDDX.z
        + vRightTexelDepthRatio.y * vShadowTexDDY.z;
}

void CalculatePCFPercentLit(in vec4 vShadowTexCoord,
                            in float fRightTexelDepthDelta,
                            in float fUpTexelDepthDelta,
                            in float fBlurRowSize,
                            out float fPercentLit)
{
    fPercentLit = 0.0;
    for (int x = m_iPCFBlurForLoopStart; x < m_iPCFBlurForLoopEnd; ++x)
    {
        for (int y = m_iPCFBlurForLoopStart; y < m_iPCFBlurForLoopEnd; ++y)
        {
            float depthcompare = vShadowTexCoord.z;
            depthcompare -= m_fShadowBiasFromGUI;
            if (USE_DERIVATIVES_FOR_DEPTH_OFFSET_FLAG != 0)
            {
                depthcompare += fRightTexelDepthDelta * (float(x)) + fUpTexelDepthDelta * (float(y));
            }
            fPercentLit += textureLod(g_txShadow,
                vec3(
                    vShadowTexCoord.x + ((float(x)) * m_fNativeTexelSizeInX),
                    vShadowTexCoord.y + ((float(y)) * m_fTexelSize),
                    depthcompare),
                0.0);
        }
    }
    fPercentLit /= fBlurRowSize;
}

void CalculateBlendAmountForInterval(in int iCurrentCascadeIndex,
                                     inout float fPixelDepth,
                                     inout float fCurrentPixelsBlendBandLocation,
                                     out float fBlendBetweenCascadesAmount)
{
    float fBlendInterval = m_fCascadeFrustumsEyeSpaceDepthsFloat4[iCurrentCascadeIndex].x;
    int fBlendIntervalbelowIndex = min(0, iCurrentCascadeIndex - 1);
    float fBelow = fBlendIntervalbelowIndex < 0 ? 0.0 : m_fCascadeFrustumsEyeSpaceDepthsFloat4[fBlendIntervalbelowIndex].x;
    fPixelDepth -= fBelow;
    fBlendInterval -= fBelow;

    fCurrentPixelsBlendBandLocation = fPixelDepth / fBlendInterval;
    fCurrentPixelsBlendBandLocation = 1.0 - fCurrentPixelsBlendBandLocation;
    fBlendBetweenCascadesAmount = fCurrentPixelsBlendBandLocation / m_fCascadeBlendArea;
}

void CalculateBlendAmountForMap(in vec4 vShadowMapTextureCoord,
                                inout float fCurrentPixelsBlendBandLocation,
                                out float fBlendBetweenCascadesAmount)
{
    vec2 distanceToOne = vec2(1.0 - vShadowMapTextureCoord.x, 1.0 - vShadowMapTextureCoord.y);
    fCurrentPixelsBlendBandLocation = min(vShadowMapTextureCoord.x, vShadowMapTextureCoord.y);
    float fCurrentPixelsBlendBandLocation2 = min(distanceToOne.x, distanceToOne.y);
    fCurrentPixelsBlendBandLocation =
        min(fCurrentPixelsBlendBandLocation, fCurrentPixelsBlendBandLocation2);
    fBlendBetweenCascadesAmount = fCurrentPixelsBlendBandLocation / m_fCascadeBlendArea;
}

void main()
{
    vec4 vDiffuse = texture(g_txDiffuse, vTexcoord);

    vec4 vShadowMapTextureCoord = vec4(0.0);
    vec4 vShadowMapTextureCoord_blend = vec4(0.0);

    vec4 vVisualizeCascadeColor = vec4(0.0, 0.0, 0.0, 1.0);

    float fPercentLit = 0.0;
    float fPercentLit_blend = 0.0;

    float fUpTextDepthWeight = 0.0;
    float fRightTextDepthWeight = 0.0;
    float fUpTextDepthWeight_blend = 0.0;
    float fRightTextDepthWeight_blend = 0.0;

    int iBlurRowSize = m_iPCFBlurForLoopEnd - m_iPCFBlurForLoopStart;
    iBlurRowSize *= iBlurRowSize;
    float fBlurRowSize = float(iBlurRowSize);

    int iCascadeFound = 0;
    int iNextCascadeIndex = 1;

    float fCurrentPixelDepth;

    fCurrentPixelDepth = vDepth;

    int iCurrentCascadeIndex = 0;

    vec4 vShadowMapTextureCoordViewSpace = vTexShadow;
    if (SELECT_CASCADE_BY_INTERVAL_FLAG != 0)
    {
        iCurrentCascadeIndex = 0;
        if (CASCADE_COUNT_FLAG > 1)
        {
            vec4 vCurrentPixelDepth = vec4(vDepth);
            vec4 fComparison = vec4(greaterThan(vCurrentPixelDepth, m_fCascadeFrustumsEyeSpaceDepthsFloat[0]));
            vec4 fComparison2 = vec4(greaterThan(vCurrentPixelDepth, m_fCascadeFrustumsEyeSpaceDepthsFloat[1]));
            float fIndex = dot(
                            vec4(float(CASCADE_COUNT_FLAG > 0),
                                 float(CASCADE_COUNT_FLAG > 1),
                                 float(CASCADE_COUNT_FLAG > 2),
                                 float(CASCADE_COUNT_FLAG > 3)),
                            fComparison)
                         + dot(
                            vec4(
                                 float(CASCADE_COUNT_FLAG > 4),
                                 float(CASCADE_COUNT_FLAG > 5),
                                 float(CASCADE_COUNT_FLAG > 6),
                                 float(CASCADE_COUNT_FLAG > 7)),
                            fComparison2);

            fIndex = min(fIndex, float(CASCADE_COUNT_FLAG - 1));
            iCurrentCascadeIndex = int(fIndex);
        }
    }

    if (SELECT_CASCADE_BY_INTERVAL_FLAG == 0)
    {
        iCurrentCascadeIndex = 0;
        if (CASCADE_COUNT_FLAG == 1)
        {
            vShadowMapTextureCoord = vShadowMapTextureCoordViewSpace * m_vCascadeScale[0];
            vShadowMapTextureCoord += m_vCascadeOffset[0];
        }
        if (CASCADE_COUNT_FLAG > 1)
        {
            for (int iCascadeIndex = 0; iCascadeIndex < CASCADE_COUNT_FLAG && iCascadeFound == 0; ++iCascadeIndex)
            {
                vShadowMapTextureCoord = vShadowMapTextureCoordViewSpace * m_vCascadeScale[iCascadeIndex];
                vShadowMapTextureCoord += m_vCascadeOffset[iCascadeIndex];

                if (min(vShadowMapTextureCoord.x, vShadowMapTextureCoord.y) > m_fMinBorderPadding
                  && max(vShadowMapTextureCoord.x, vShadowMapTextureCoord.y) < m_fMaxBorderPadding)
                {
                    iCurrentCascadeIndex = iCascadeIndex;
                    iCascadeFound = 1;
                }
            }
        }
    }

    vec4 color = vec4(0.0);

    if (BLEND_BETWEEN_CASCADE_LAYERS_FLAG != 0)
    {
        iNextCascadeIndex = min(CASCADE_COUNT_FLAG - 1, iCurrentCascadeIndex + 1);
    }

    float fBlendBetweenCascadesAmount = 1.0;
    float fCurrentPixelsBlendBandLocation = 1.0;

    if (SELECT_CASCADE_BY_INTERVAL_FLAG != 0)
    {
        if (BLEND_BETWEEN_CASCADE_LAYERS_FLAG != 0 && CASCADE_COUNT_FLAG > 1)
        {
            CalculateBlendAmountForInterval(iCurrentCascadeIndex, fCurrentPixelDepth,
                fCurrentPixelsBlendBandLocation, fBlendBetweenCascadesAmount);
        }
    }
    else
    {
        if (BLEND_BETWEEN_CASCADE_LAYERS_FLAG != 0)
        {
            CalculateBlendAmountForMap(vShadowMapTextureCoord,
                fCurrentPixelsBlendBandLocation, fBlendBetweenCascadesAmount);
        }
    }

    vec3 vShadowMapTextureCoordDDX = vec3(0.0);
    vec3 vShadowMapTextureCoordDDY = vec3(0.0);
    if (USE_DERIVATIVES_FOR_DEPTH_OFFSET_FLAG != 0)
    {
        vShadowMapTextureCoordDDX = dFdx(vShadowMapTextureCoordViewSpace).xyz;
        vShadowMapTextureCoordDDY = dFdy(vShadowMapTextureCoordViewSpace).xyz;

        vShadowMapTextureCoordDDX *= m_vCascadeScale[iCurrentCascadeIndex].xyz;
        vShadowMapTextureCoordDDY *= m_vCascadeScale[iCurrentCascadeIndex].xyz;
    }

    ComputeCoordinatesTransform(iCurrentCascadeIndex,
                                vInterpPos,
                                vShadowMapTextureCoord,
                                vShadowMapTextureCoordViewSpace);

    vVisualizeCascadeColor = vCascadeColorsMultiplier[iCurrentCascadeIndex];

    if (USE_DERIVATIVES_FOR_DEPTH_OFFSET_FLAG != 0)
    {
        CalculateRightAndUpTexelDepthDeltas(vShadowMapTextureCoordDDX, vShadowMapTextureCoordDDY,
                                            fUpTextDepthWeight, fRightTextDepthWeight);
    }

    CalculatePCFPercentLit(vShadowMapTextureCoord, fRightTextDepthWeight,
                           fUpTextDepthWeight, fBlurRowSize, fPercentLit);

    if (BLEND_BETWEEN_CASCADE_LAYERS_FLAG != 0 && CASCADE_COUNT_FLAG > 1)
    {
        if (fCurrentPixelsBlendBandLocation < m_fCascadeBlendArea)
        {
            if (SELECT_CASCADE_BY_INTERVAL_FLAG == 0)
            {
                vShadowMapTextureCoord_blend = vShadowMapTextureCoordViewSpace * m_vCascadeScale[iNextCascadeIndex];
                vShadowMapTextureCoord_blend += m_vCascadeOffset[iNextCascadeIndex];
            }

            ComputeCoordinatesTransform(iNextCascadeIndex, vInterpPos,
                                        vShadowMapTextureCoord_blend,
                                        vShadowMapTextureCoordViewSpace);

            if (fCurrentPixelsBlendBandLocation < m_fCascadeBlendArea)
            {
                if (USE_DERIVATIVES_FOR_DEPTH_OFFSET_FLAG != 0)
                {
                    CalculateRightAndUpTexelDepthDeltas(vShadowMapTextureCoordDDX,
                                                        vShadowMapTextureCoordDDY,
                                                        fUpTextDepthWeight_blend,
                                                        fRightTextDepthWeight_blend);
                }
                CalculatePCFPercentLit(vShadowMapTextureCoord_blend, fRightTextDepthWeight_blend,
                                       fUpTextDepthWeight_blend, fBlurRowSize, fPercentLit_blend);
                fPercentLit = mix(fPercentLit_blend, fPercentLit, fBlendBetweenCascadesAmount);
            }
        }
    }

    if (m_iVisualizeCascades == 0) vVisualizeCascadeColor = vec4(1.0, 1.0, 1.0, 1.0);

    vec3 vLightDir1 = vec3(-1.0, 1.0, -1.0);
    vec3 vLightDir2 = vec3(1.0, 1.0, -1.0);
    vec3 vLightDir3 = vec3(0.0, -1.0, 0.0);
    vec3 vLightDir4 = vec3(1.0, 1.0, 1.0);
    float fLighting =
                      clamp(dot(vLightDir1, vNormal), 0.0, 1.0) * 0.05 +
                      clamp(dot(vLightDir2, vNormal), 0.0, 1.0) * 0.05 +
                      clamp(dot(vLightDir3, vNormal), 0.0, 1.0) * 0.05 +
                      clamp(dot(vLightDir4, vNormal), 0.0, 1.0) * 0.05;

    vec4 vShadowLighting = vec4(fLighting * 0.5);
    fLighting += clamp(dot(m_vLightDir, vNormal), 0.0, 1.0);
    fLighting = mix(vShadowLighting, vec4(fLighting), fPercentLit).x;

    oColor = fLighting * vVisualizeCascadeColor * vDiffuse;
}
