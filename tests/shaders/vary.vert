#version 450

layout(location = 0) in vec2 aPosition;

layout(location = 0) out vec4 vColor;
layout(location = 1) out vec4 vUnread;

void main()
{
    vColor = vec4(aPosition * 0.5 + 0.5, 0.25, 1.0);
    vUnread = vec4(aPosition, 1.0, 1.0);
    gl_Position = vec4(aPosition, 0.5, 1.0);
}
