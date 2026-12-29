#version 450

layout(set = 3, binding = 0, rgba8) uniform image2D uImage;

layout(location = 0) out vec4 oColor;

void main()
{
    oColor = imageLoad(uImage, ivec2(0));
}
