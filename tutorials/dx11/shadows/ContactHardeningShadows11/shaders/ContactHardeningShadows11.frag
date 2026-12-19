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

layout(set = 1, binding = 0) uniform sampler2D g_txScene;
layout(set = 1, binding = 1) uniform sampler2D g_txShadowMap;
layout(set = 1, binding = 2) uniform sampler2DShadow g_txShadowMapCmp;

layout(location = 0) in vec4 f4Diffuse;
layout(location = 1) in vec2 f2TexCoord;
layout(location = 2) in vec4 f4SMC;

layout(location = 0) out vec4 f4Color;

#define FILTER_SIZE 11
#define FS FILTER_SIZE
#define FS2 (FILTER_SIZE / 2)

const float C3[11][11] = float[11][11](
    float[11](1.0,1.0,1.0,1.0,1.0,1.0,1.0,1.0,1.0,1.0,1.0),
    float[11](1.0,1.0,1.0,1.0,1.0,1.0,1.0,1.0,1.0,1.0,1.0),
    float[11](1.0,1.0,1.0,1.0,1.0,1.0,1.0,1.0,1.0,1.0,1.0),
    float[11](1.0,1.0,1.0,1.0,1.0,1.0,1.0,1.0,1.0,1.0,1.0),
    float[11](1.0,1.0,1.0,1.0,1.0,1.0,1.0,1.0,1.0,1.0,1.0),
    float[11](1.0,1.0,1.0,1.0,1.0,1.0,1.0,1.0,1.0,1.0,1.0),
    float[11](1.0,1.0,1.0,1.0,1.0,1.0,1.0,1.0,1.0,1.0,1.0),
    float[11](1.0,1.0,1.0,1.0,1.0,1.0,1.0,1.0,1.0,1.0,1.0),
    float[11](1.0,1.0,1.0,1.0,1.0,1.0,1.0,1.0,1.0,1.0,1.0),
    float[11](1.0,1.0,1.0,1.0,1.0,1.0,1.0,1.0,1.0,1.0,1.0),
    float[11](1.0,1.0,1.0,1.0,1.0,1.0,1.0,1.0,1.0,1.0,1.0));

const float C2[11][11] = float[11][11](
    float[11](0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0),
    float[11](0.0,0.2,0.2,0.2,0.2,0.2,0.2,0.2,0.2,0.2,0.0),
    float[11](0.0,0.2,1.0,1.0,1.0,1.0,1.0,1.0,1.0,0.2,0.0),
    float[11](0.0,0.2,1.0,1.0,1.0,1.0,1.0,1.0,1.0,0.2,0.0),
    float[11](0.0,0.2,1.0,1.0,1.0,1.0,1.0,1.0,1.0,0.2,0.0),
    float[11](0.0,0.2,1.0,1.0,1.0,1.0,1.0,1.0,1.0,0.2,0.0),
    float[11](0.0,0.2,1.0,1.0,1.0,1.0,1.0,1.0,1.0,0.2,0.0),
    float[11](0.0,0.2,1.0,1.0,1.0,1.0,1.0,1.0,1.0,0.2,0.0),
    float[11](0.0,0.2,1.0,1.0,1.0,1.0,1.0,1.0,1.0,0.2,0.0),
    float[11](0.0,0.2,0.2,0.2,0.2,0.2,0.2,0.2,0.2,0.2,0.0),
    float[11](0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0));

const float C1[11][11] = float[11][11](
    float[11](0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0),
    float[11](0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0),
    float[11](0.0,0.0,0.2,0.2,0.2,0.2,0.2,0.2,0.2,0.0,0.0),
    float[11](0.0,0.0,0.2,1.0,1.0,1.0,1.0,1.0,0.2,0.0,0.0),
    float[11](0.0,0.0,0.2,1.0,1.0,1.0,1.0,1.0,0.2,0.0,0.0),
    float[11](0.0,0.0,0.2,1.0,1.0,1.0,1.0,1.0,0.2,0.0,0.0),
    float[11](0.0,0.0,0.2,1.0,1.0,1.0,1.0,1.0,0.2,0.0,0.0),
    float[11](0.0,0.0,0.2,1.0,1.0,1.0,1.0,1.0,0.2,0.0,0.0),
    float[11](0.0,0.0,0.2,0.2,0.2,0.2,0.2,0.2,0.2,0.0,0.0),
    float[11](0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0),
    float[11](0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0));

const float C0[11][11] = float[11][11](
    float[11](0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0),
    float[11](0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0),
    float[11](0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0),
    float[11](0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0),
    float[11](0.0,0.0,0.0,0.0,0.8,0.8,0.8,0.0,0.0,0.0,0.0),
    float[11](0.0,0.0,0.0,0.0,0.8,1.0,0.8,0.0,0.0,0.0,0.0),
    float[11](0.0,0.0,0.0,0.0,0.8,0.8,0.8,0.0,0.0,0.0,0.0),
    float[11](0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0),
    float[11](0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0),
    float[11](0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0),
    float[11](0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0,0.0));

float Fw(int r, int c, float fL)
{
    return (1.0 - fL) * (1.0 - fL) * (1.0 - fL) * C0[r][c] +
           fL * fL * fL * C3[r][c] +
           3.0f * (1.0 - fL) * (1.0 - fL) * fL * C1[r][c] +
           3.0f * fL * fL * (1.0 - fL) * C2[r][c];
}

#define BLOCKER_FILTER_SIZE 11
#define BFS BLOCKER_FILTER_SIZE
#define BFS2 (BLOCKER_FILTER_SIZE / 2)

#define SUN_WIDTH g_fSunWidth

vec4 v1[FS2 + 1];
vec2 v0[FS2 + 1];

#define BLOCKER_TAP(col, row) \
    { \
        vec4 d4 = textureGatherOffset(g_txShadowMap, tc.xy, ivec2(col, row)); \
        vec4 b4 = mix(vec4(1.0), vec4(0.0), lessThanEqual(tc.zzzz, d4)); \
        blockerCount += dot(b4, vec4(1.0)); \
        avgBlockerDepth += dot(d4, b4); \
    }

#define BLOCKER_ROW(row) \
    BLOCKER_TAP(-5, row) BLOCKER_TAP(-3, row) BLOCKER_TAP(-1, row) BLOCKER_TAP(1, row) BLOCKER_TAP(3, row) BLOCKER_TAP(5, row)

void FilterRow(int row, vec2 fc, float fRatio, inout float s)
{
    for (int col = -FS2; col <= FS2; col += 2)
    {
        if (col == -FS2)
        {
            s += (1 - fc.y) * (v1[0].w * (Fw(row + FS2, 0, fRatio) - Fw(row + FS2, 0, fRatio) * fc.x) + v1[0].z * (fc.x * (Fw(row + FS2, 0, fRatio) - Fw(row + FS2, 1, fRatio)) + Fw(row + FS2, 1, fRatio)));
            s += (fc.y) * (v1[0].x * (Fw(row + FS2, 0, fRatio) - Fw(row + FS2, 0, fRatio) * fc.x) + v1[0].y * (fc.x * (Fw(row + FS2, 0, fRatio) - Fw(row + FS2, 1, fRatio)) + Fw(row + FS2, 1, fRatio)));
            if (row > -FS2)
            {
                s += (1 - fc.y) * (v0[0].x * (Fw(row + FS2 - 1, 0, fRatio) - Fw(row + FS2 - 1, 0, fRatio) * fc.x) + v0[0].y * (fc.x * (Fw(row + FS2 - 1, 0, fRatio) - Fw(row + FS2 - 1, 1, fRatio)) + Fw(row + FS2 - 1, 1, fRatio)));
                s += (fc.y) * (v1[0].w * (Fw(row + FS2 - 1, 0, fRatio) - Fw(row + FS2 - 1, 0, fRatio) * fc.x) + v1[0].z * (fc.x * (Fw(row + FS2 - 1, 0, fRatio) - Fw(row + FS2 - 1, 1, fRatio)) + Fw(row + FS2 - 1, 1, fRatio)));
            }
        }
        else if (col == FS2)
        {
            s += (1 - fc.y) * (v1[FS2].w * (fc.x * (Fw(row + FS2, FS - 2, fRatio) - Fw(row + FS2, FS - 1, fRatio)) + Fw(row + FS2, FS - 1, fRatio)) + v1[FS2].z * fc.x * Fw(row + FS2, FS - 1, fRatio));
            s += (fc.y) * (v1[FS2].x * (fc.x * (Fw(row + FS2, FS - 2, fRatio) - Fw(row + FS2, FS - 1, fRatio)) + Fw(row + FS2, FS - 1, fRatio)) + v1[FS2].y * fc.x * Fw(row + FS2, FS - 1, fRatio));
            if (row > -FS2)
            {
                s += (1 - fc.y) * (v0[FS2].x * (fc.x * (Fw(row + FS2 - 1, FS - 2, fRatio) - Fw(row + FS2 - 1, FS - 1, fRatio)) + Fw(row + FS2 - 1, FS - 1, fRatio)) + v0[FS2].y * fc.x * Fw(row + FS2 - 1, FS - 1, fRatio));
                s += (fc.y) * (v1[FS2].w * (fc.x * (Fw(row + FS2 - 1, FS - 2, fRatio) - Fw(row + FS2 - 1, FS - 1, fRatio)) + Fw(row + FS2 - 1, FS - 1, fRatio)) + v1[FS2].z * fc.x * Fw(row + FS2 - 1, FS - 1, fRatio));
            }
        }
        else
        {
            s += (1 - fc.y) * (v1[(col + FS2) / 2].w * (fc.x * (Fw(row + FS2, col + FS2 - 1, fRatio) - Fw(row + FS2, col + FS2 + 0, fRatio)) + Fw(row + FS2, col + FS2 + 0, fRatio)) + v1[(col + FS2) / 2].z * (fc.x * (Fw(row + FS2, col + FS2 - 0, fRatio) - Fw(row + FS2, col + FS2 + 1, fRatio)) + Fw(row + FS2, col + FS2 + 1, fRatio)));
            s += (fc.y) * (v1[(col + FS2) / 2].x * (fc.x * (Fw(row + FS2, col + FS2 - 1, fRatio) - Fw(row + FS2, col + FS2 + 0, fRatio)) + Fw(row + FS2, col + FS2 + 0, fRatio)) + v1[(col + FS2) / 2].y * (fc.x * (Fw(row + FS2, col + FS2 - 0, fRatio) - Fw(row + FS2, col + FS2 + 1, fRatio)) + Fw(row + FS2, col + FS2 + 1, fRatio)));
            if (row > -FS2)
            {
                s += (1 - fc.y) * (v0[(col + FS2) / 2].x * (fc.x * (Fw(row + FS2 - 1, col + FS2 - 1, fRatio) - Fw(row + FS2 - 1, col + FS2 + 0, fRatio)) + Fw(row + FS2 - 1, col + FS2 + 0, fRatio)) + v0[(col + FS2) / 2].y * (fc.x * (Fw(row + FS2 - 1, col + FS2 - 0, fRatio) - Fw(row + FS2 - 1, col + FS2 + 1, fRatio)) + Fw(row + FS2 - 1, col + FS2 + 1, fRatio)));
                s += (fc.y) * (v1[(col + FS2) / 2].w * (fc.x * (Fw(row + FS2 - 1, col + FS2 - 1, fRatio) - Fw(row + FS2 - 1, col + FS2 + 0, fRatio)) + Fw(row + FS2 - 1, col + FS2 + 0, fRatio)) + v1[(col + FS2) / 2].z * (fc.x * (Fw(row + FS2 - 1, col + FS2 - 0, fRatio) - Fw(row + FS2 - 1, col + FS2 + 1, fRatio)) + Fw(row + FS2 - 1, col + FS2 + 1, fRatio)));
            }
        }

        if (row != FS2)
        {
            v0[(col + FS2) / 2] = v1[(col + FS2) / 2].xy;
        }
    }
}

#define FILTER_ROW(row) \
    { \
        v1[0] = textureGatherOffset(g_txShadowMapCmp, tc.xy, tc.z, ivec2(-5, row)); \
        v1[1] = textureGatherOffset(g_txShadowMapCmp, tc.xy, tc.z, ivec2(-3, row)); \
        v1[2] = textureGatherOffset(g_txShadowMapCmp, tc.xy, tc.z, ivec2(-1, row)); \
        v1[3] = textureGatherOffset(g_txShadowMapCmp, tc.xy, tc.z, ivec2(1, row)); \
        v1[4] = textureGatherOffset(g_txShadowMapCmp, tc.xy, tc.z, ivec2(3, row)); \
        v1[5] = textureGatherOffset(g_txShadowMapCmp, tc.xy, tc.z, ivec2(5, row)); \
        FilterRow(row, fc, fRatio, s); \
    }

float shadow(vec3 tc)
{
    float s = 0.0f;
    vec2 stc = (g_vShadowMapDimensions.xy * tc.xy) + vec2(0.5, 0.5);
    vec2 tcs = floor(stc);
    vec2 fc;
    int row;
    int col;
    float w = 0.0;
    float avgBlockerDepth = 0;
    float blockerCount = 0;
    float fRatio;

    fc = stc - tcs;
    tc.xy = tc.xy - (fc * g_vShadowMapDimensions.zw);

    BLOCKER_ROW(-5) BLOCKER_ROW(-3) BLOCKER_ROW(-1) BLOCKER_ROW(1) BLOCKER_ROW(3) BLOCKER_ROW(5)

    if (blockerCount > 0.0)
    {
        avgBlockerDepth /= blockerCount;
        fRatio = clamp(((tc.z - avgBlockerDepth) * SUN_WIDTH) / avgBlockerDepth, 0.0, 1.0);
        fRatio *= fRatio;
    }
    else
    {
        fRatio = 0.0;
    }

    for (row = 0; row < FS; ++row)
    {
        for (col = 0; col < FS; ++col)
        {
            w += Fw(row, col, fRatio);
        }
    }

    FILTER_ROW(-5) FILTER_ROW(-3) FILTER_ROW(-1) FILTER_ROW(1) FILTER_ROW(3) FILTER_ROW(5)

    return s / w;
}

void main()
{
    vec3 LSp = f4SMC.xyz / f4SMC.w;

    vec2 ShadowTexC = 0.5 * LSp.xy + vec2(0.5, 0.5);

    vec3 f3TC = vec3(ShadowTexC, LSp.z - 0.005f);
    float fShadow = shadow(f3TC);

    f4Color = clamp(vec4(0.3, 0.3, 0.3, 0.0) + (fShadow * f4Diffuse), 0.0, 1.0) * texture(g_txScene, f2TexCoord);
}
