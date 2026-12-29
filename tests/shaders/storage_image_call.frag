#version 450

layout(set = 3, binding = 0) uniform writeonly image2D uImage;

void put(writeonly image2D target)
{
    imageStore(target, ivec2(0), vec4(1.0));
}

layout(location = 0) out vec4 oColor;

void main()
{
    put(uImage);
    oColor = vec4(1.0);
}
