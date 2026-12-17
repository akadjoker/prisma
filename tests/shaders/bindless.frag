#version 450
#extension GL_EXT_nonuniform_qualifier : require

layout(set = 4, binding = 0) uniform texture2D uTextures[];
layout(set = 4, binding = 0) uniform texture2DArray uLayers[];
layout(set = 4, binding = 1) uniform sampler uSamplers[];

layout(push_constant) uniform BindlessPush
{
    layout(offset = 4) uint uLeft;
    uint uRight;
    uint uArray;
    uint uSampler;
} bindlessPush;

layout(location = 0) out vec4 oColor;

void main()
{
    if (bindlessPush.uArray != 0u)
    {
        oColor = texture(sampler2DArray(uLayers[bindlessPush.uArray],
                                 uSamplers[bindlessPush.uSampler]),
                vec3(0.5, 0.5, 1.0));
        return;
    }
    const uint index = uint(gl_FragCoord.x) < 40u ? bindlessPush.uLeft : bindlessPush.uRight;
    oColor = texture(sampler2D(uTextures[nonuniformEXT(index)], uSamplers[bindlessPush.uSampler]),
            vec2(0.5));
}
