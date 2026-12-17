#version 450

layout(location = 0) in vec2 aPosition;
layout(location = 1) in vec3 aColor;

layout(push_constant) uniform Spin
{
    float uAngle;
    float uAspect;
} spin;

layout(location = 0) out vec3 vColor;

void main()
{
    const float c = cos(spin.uAngle);
    const float s = sin(spin.uAngle);
    const vec2 turned = vec2(c * aPosition.x - s * aPosition.y, s * aPosition.x + c * aPosition.y);
    vColor = aColor;
    gl_Position = vec4(turned.x / spin.uAspect, turned.y, 0.0, 1.0);
}
