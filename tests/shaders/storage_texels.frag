#version 450

layout(set = 3, binding = 0, rgba8) uniform writeonly imageBuffer uImage;

layout(location = 0) out vec4 oColor;

void main()
{
    imageStore(uImage, 0, vec4(1.0));
    oColor = vec4(1.0);
}
