#version 450
#pragma use_storage_buffer

layout(set = 2, binding = 0, std430) readonly buffer Colors
{
    vec4 uColors[2];
};

layout(location = 0) out vec4 oColor;

void main()
{
    oColor = uColors[1];
}
