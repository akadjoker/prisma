// Ported from DirectX SDK Samples DumpToTexture.hlsl (MIT, Microsoft)
#version 450

layout(set = 0, binding = 0, std140) uniform cbPS
{
    uvec4 g_param;
};

layout(set = 2, binding = 0, std430) readonly buffer BufferBlock
{
    vec4 buf[];
};

layout(location = 0) out vec4 oColor;

void main()
{
    oColor = buf[uint((gl_FragCoord.x - 0.5) + (gl_FragCoord.y - 0.5) * float(g_param.x))];
}
