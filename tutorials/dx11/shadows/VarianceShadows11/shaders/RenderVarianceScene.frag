// Ported from DirectX SDK Samples RenderVarianceScene.hlsl (MIT, Microsoft)
#version 450

layout(constant_id = 0) const int CASCADE_COUNT_FLAG = 3;
layout(constant_id = 1) const int BLEND_BETWEEN_CASCADE_LAYERS_FLAG = 0;
layout(constant_id = 2) const int SELECT_CASCADE_BY_INTERVAL_FLAG = 0;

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
    float m_fMinBorderPadding;
    float m_fMaxBorderPadding;
    float m_fCascadeBlendArea;
    float m_fTexelSize;
    float m_fNativeTexelSizeInX;
    vec4 m_fCascadeFrustumsEyeSpaceDepthsData[2];
    vec3 m_vLightDir;
    float m_fPaddingCB4;
};

layout(set = 1, binding = 0) uniform sampler2D g_txDiffuse;
layout(set = 1, binding = 5) uniform sampler2DArray g_txShadow;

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

float CascadeFrustumsEyeSpaceDepth(int index)
{
    return m_fCascadeFrustumsEyeSpaceDepthsData[index / 4][index % 4];
}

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
    vShadowTexCoord.w = vShadowTexCoord.z;
    vShadowTexCoord.z = float(iCascadeIndex);
}

void CalculateVarianceShadow(in vec4 vShadowTexCoord, in vec4 vShadowMapTextureCoordViewSpace, int iCascade, out float fPercentLit)
{
    fPercentLit = 0.0;

    vec2 mapDepth = vec2(0.0);

    vec3 vShadowTexCoordDDX = dFdx(vShadowMapTextureCoordViewSpace).xyz;
    vShadowTexCoordDDX *= m_vCascadeScale[iCascade].xyz;
    vec3 vShadowTexCoordDDY = dFdy(vShadowMapTextureCoordViewSpace).xyz;
    vShadowTexCoordDDY *= m_vCascadeScale[iCascade].xyz;

    mapDepth += textureGrad(g_txShadow, vShadowTexCoord.xyz,
                            vShadowTexCoordDDX.xy,
                            vShadowTexCoordDDY.xy).rg;

    float fAvgZ = mapDepth.x;
    float fAvgZ2 = mapDepth.y;

    if (vShadowTexCoord.w <= fAvgZ)
    {
        fPercentLit = 1.0;
    }
    else
    {
        float variance = (fAvgZ2) - (fAvgZ * fAvgZ);
        variance = min(1.0, max(0.0, variance + 0.00001));

        float mean = fAvgZ;
        float d = vShadowTexCoord.w - mean;
        float p_max = variance / (variance + d * d);

        fPercentLit = pow(p_max, 4.0);
    }
}

void CalculateBlendAmountForInterval(in int iNextCascadeIndex,
                                     inout float fPixelDepth,
                                     inout float fCurrentPixelsBlendBandLocation,
                                     out float fBlendBetweenCascadesAmount)
{
    float fBlendInterval = CascadeFrustumsEyeSpaceDepth(iNextCascadeIndex - 1);
    if (iNextCascadeIndex > 1)
    {
        fPixelDepth -= CascadeFrustumsEyeSpaceDepth(iNextCascadeIndex - 2);
        fBlendInterval -= CascadeFrustumsEyeSpaceDepth(iNextCascadeIndex - 2);
    }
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

    vec4 vShadowMapTextureCoordViewSpace = vec4(0.0);
    vec4 vShadowMapTextureCoord = vec4(0.0);
    vec4 vShadowMapTextureCoord_blend = vec4(0.0);

    vec4 vVisualizeCascadeColor = vec4(0.0, 0.0, 0.0, 1.0);

    float fPercentLit = 0.0;
    float fPercentLit_blend = 0.0;

    int iCascadeFound = 0;
    int iCurrentCascadeIndex = 1;
    int iNextCascadeIndex = 0;

    float fCurrentPixelDepth;

    fCurrentPixelDepth = vDepth;

    vShadowMapTextureCoordViewSpace = vTexShadow;

    if (SELECT_CASCADE_BY_INTERVAL_FLAG != 0)
    {
        iCurrentCascadeIndex = 0;
        if (CASCADE_COUNT_FLAG > 1)
        {
            vec4 vCurrentPixelDepth = vec4(vDepth);
            vec4 fComparison = vec4(greaterThan(vCurrentPixelDepth, m_fCascadeFrustumsEyeSpaceDepthsData[0]));
            vec4 fComparison2 = vec4(greaterThan(vCurrentPixelDepth, m_fCascadeFrustumsEyeSpaceDepthsData[1]));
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

    vVisualizeCascadeColor = vCascadeColorsMultiplier[iCurrentCascadeIndex];

    ComputeCoordinatesTransform(iCurrentCascadeIndex, vInterpPos, vShadowMapTextureCoord, vShadowMapTextureCoordViewSpace);

    if (BLEND_BETWEEN_CASCADE_LAYERS_FLAG != 0 && CASCADE_COUNT_FLAG > 1)
    {
        iNextCascadeIndex = min(CASCADE_COUNT_FLAG - 1, iCurrentCascadeIndex + 1);
        if (SELECT_CASCADE_BY_INTERVAL_FLAG == 0)
        {
            vShadowMapTextureCoord_blend = vShadowMapTextureCoordViewSpace * m_vCascadeScale[iNextCascadeIndex];
            vShadowMapTextureCoord_blend += m_vCascadeOffset[iNextCascadeIndex];
        }
        ComputeCoordinatesTransform(iNextCascadeIndex, vInterpPos, vShadowMapTextureCoord_blend, vShadowMapTextureCoordViewSpace);
    }
    float fBlendBetweenCascadesAmount = 1.0;
    float fCurrentPixelsBlendBandLocation = 1.0;

    if (SELECT_CASCADE_BY_INTERVAL_FLAG != 0)
    {
        if (CASCADE_COUNT_FLAG > 1 && BLEND_BETWEEN_CASCADE_LAYERS_FLAG != 0)
        {
            CalculateBlendAmountForInterval(iNextCascadeIndex, fCurrentPixelDepth,
                fCurrentPixelsBlendBandLocation, fBlendBetweenCascadesAmount);
        }
    }
    else
    {
        if (CASCADE_COUNT_FLAG > 1 && BLEND_BETWEEN_CASCADE_LAYERS_FLAG != 0)
        {
            CalculateBlendAmountForMap(vShadowMapTextureCoord,
                fCurrentPixelsBlendBandLocation, fBlendBetweenCascadesAmount);
        }
    }

    CalculateVarianceShadow(vShadowMapTextureCoord, vShadowMapTextureCoordViewSpace,
                            iCurrentCascadeIndex, fPercentLit);

    if (BLEND_BETWEEN_CASCADE_LAYERS_FLAG != 0 && CASCADE_COUNT_FLAG > 1)
    {
        if (fCurrentPixelsBlendBandLocation < m_fCascadeBlendArea)
        {
            float fDivergence = abs(dFdy(vShadowMapTextureCoord_blend.z)) +
                abs(dFdx(vShadowMapTextureCoord_blend.z));
            CalculateVarianceShadow(vShadowMapTextureCoord_blend, vShadowMapTextureCoordViewSpace,
                                    iNextCascadeIndex, fPercentLit_blend);

            fPercentLit = mix(fPercentLit_blend, fPercentLit, fBlendBetweenCascadesAmount);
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
