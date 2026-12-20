#version 450

layout(location = 0) in vec2 aPosition;
layout(location = 1) in vec2 aCenter;
layout(location = 2) in vec4 aColor;

layout(push_constant) uniform Spin
{
    float uCos;
    float uSin;
    float uScaleX;
    float uScaleY;
} spin;

layout(location = 0) out vec4 vColor;

void main()
{
    const vec2 turned = vec2(aPosition.x * spin.uCos - aPosition.y * spin.uSin,
            aPosition.x * spin.uSin + aPosition.y * spin.uCos);
    vColor = aColor;
    gl_Position = vec4(aCenter + turned * vec2(spin.uScaleX, spin.uScaleY), 0.0, 1.0);
}
