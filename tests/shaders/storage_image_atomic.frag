#version 450

layout(set = 3, binding = 0, r32ui) uniform uimage2D uImage;

layout(location = 0) out vec4 oColor;

void main()
{
    imageAtomicAdd(uImage, ivec2(0), 1u);
    oColor = vec4(1.0);
}
