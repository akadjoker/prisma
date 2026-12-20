#version 450

layout(location = 0) in vec2 aPosition;

layout(location = 0) out vec4 vColor;

void main()
{
    vColor = vec4(float(gl_VertexIndex / 3) * 40.0, float(gl_InstanceIndex) * 40.0, 0.0, 255.0) /
             255.0;
    gl_Position = vec4(aPosition, 0.5, 1.0);
}
