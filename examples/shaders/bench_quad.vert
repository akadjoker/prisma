#version 450

layout(location = 0) in vec2 aPosition;
layout(location = 1) in vec2 aUv;

layout(location = 0) out vec2 vUv;

void main()
{
    vUv = aUv;
    gl_Position = vec4(aPosition, 0.0, 1.0);
}
