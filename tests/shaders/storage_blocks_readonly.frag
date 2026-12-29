#version 450

layout(set = 2, binding = 0, std430) readonly buffer Colors
{
    vec4 uColor;
} uBlocks[2];

layout(location = 0) out vec4 oColor;

void main()
{
    oColor = uBlocks[1].uColor;
}
