#version 450

layout(location = 0) out vec4 oColor;

void main()
{
    oColor = gl_FragCoord.y < 8.0 ? vec4(1.0, 0.0, 0.0, 1.0) : vec4(0.0, 1.0, 0.0, 1.0);
}
