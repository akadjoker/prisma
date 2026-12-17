#version 450

layout(location = 0, index = 0) out vec4 oColor;
layout(location = 0, index = 1) out vec4 oFactor;

void main()
{
    oColor = vec4(1.0);
    oFactor = vec4(0.25, 0.5, 0.75, 1.0);
}
