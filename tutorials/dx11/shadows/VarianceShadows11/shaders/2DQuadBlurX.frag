// Ported from DirectX SDK Samples 2DQuadShaders.hlsl (MIT, Microsoft)
#version 450

layout(constant_id = 0) const int SEPERABLE_BLUR_KERNEL_SIZE = 3;

const int BLUR_KERNEL_BEGIN = SEPERABLE_BLUR_KERNEL_SIZE / -2;
const int BLUR_KERNEL_END = SEPERABLE_BLUR_KERNEL_SIZE / 2 + 1;

layout(set = 0, binding = 2, std140) uniform cbblur
{
    int g_iLayer;
};

layout(set = 1, binding = 5) uniform sampler2DArray g_txShadow;

layout(location = 0) in vec2 vTex;

layout(location = 0) out vec2 oColor;

#define TAP(n) \
    if (BLUR_KERNEL_BEGIN <= (n) && (n) < BLUR_KERNEL_END) \
        dep += textureOffset(g_txShadow, vec3(vTex.x, vTex.y, float(g_iLayer)), ivec2((n), 0)).rg;

void main()
{
    float FLOAT_BLUR_KERNEL_SIZE = float(SEPERABLE_BLUR_KERNEL_SIZE);
    vec2 dep = vec2(0.0);
    TAP(-7)
    TAP(-6)
    TAP(-5)
    TAP(-4)
    TAP(-3)
    TAP(-2)
    TAP(-1)
    TAP(0)
    TAP(1)
    TAP(2)
    TAP(3)
    TAP(4)
    TAP(5)
    TAP(6)
    TAP(7)
    dep /= FLOAT_BLUR_KERNEL_SIZE;
    oColor = dep;
}
