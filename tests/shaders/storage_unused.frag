#version 450

layout(set = 2, binding = 0, std430) buffer Colors
{
    vec4 uColors[2];
};
layout(set = 3, binding = 0, rgba8) uniform image2D uImage;

layout(location = 0) out vec4 oColor;

void main()
{
    oColor = vec4(1.0);
}
