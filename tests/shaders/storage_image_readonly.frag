#version 450

layout(set = 3, binding = 0, rgba8) uniform readonly image2D uImage;
layout(set = 3, binding = 1, rgba8) uniform readonly image2D uImages[2];

layout(location = 0) out vec4 oColor;

void main()
{
    oColor = imageLoad(uImage, ivec2(0)) + imageLoad(uImages[1], ivec2(0));
}
