#version 450

layout(location = 0) in vec2 aPosition;

layout(constant_id = 0) const float kShift = 0.0;

void main()
{
    gl_Position = vec4(aPosition.x + kShift, aPosition.y, 0.0, 1.0);
}
