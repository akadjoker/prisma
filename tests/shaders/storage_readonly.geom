#version 450

layout(points) in;
layout(points, max_vertices = 1) out;

layout(set = 2, binding = 0, std430) readonly buffer Colors
{
    vec4 uPlaces[];
};

void main()
{
    gl_Position = uPlaces[0];
    gl_PointSize = 1.0;
    EmitVertex();
}
