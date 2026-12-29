#version 450

layout(set = 2, binding = 0, std430) readonly buffer Colors
{
    vec4 uPlaces[];
};

void main()
{
    gl_Position = uPlaces[gl_VertexIndex];
}
