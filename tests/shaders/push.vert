#version 450

layout(location = 0) in vec2 aPosition;

layout(push_constant) uniform VertexPush
{
    float uShift;
} vertexPush;

void main()
{
    gl_Position = vec4(aPosition.x + vertexPush.uShift, aPosition.y, 0.0, 1.0);
}
