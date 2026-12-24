#version 450

layout(location = 0) out vec4 oColor;

void main()
{
    oColor = vec4(gl_PointCoord, 1.0 - gl_PointCoord.y, 1.0);
}
