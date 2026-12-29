#version 450

layout(set = 2, binding = 1, std430) buffer Colors
{
    vec4 uColors[2];
};

layout(location = 0) out vec4 oColor;

void main()
{
    uColors[0] = vec4(0.0, 1.0, 0.0, 1.0);
    oColor = uColors[1];
}
