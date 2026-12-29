#version 450

layout(set = 2, binding = 0, std430) buffer Colors
{
    readonly vec4 uFirst;
    readonly vec4 uSecond;
};

layout(location = 0) out vec4 oColor;

void main()
{
    oColor = uFirst + uSecond;
}
