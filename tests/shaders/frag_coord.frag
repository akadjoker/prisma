#version 450

layout(location = 0) out vec4 oColor;

void main()
{
    oColor = gl_FragCoord.x < 16.0 ? vec4(1.0, 0.0, 0.0, 1.0) : vec4(0.0, 1.0, 0.0, 1.0);
}
