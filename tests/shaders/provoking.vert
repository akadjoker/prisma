#version 450

layout(location = 0) in vec2 aPosition;

layout(location = 0) flat out vec3 vColor;

void main()
{
    const vec3 colors[6] = vec3[](vec3(1.0, 0.0, 0.0), vec3(0.0, 1.0, 0.0), vec3(0.0, 0.0, 1.0),
            vec3(1.0, 1.0, 1.0), vec3(1.0, 1.0, 0.0), vec3(0.0, 1.0, 1.0));
    vColor = colors[gl_VertexIndex % 6];
    gl_Position = vec4(aPosition, 0.5, 1.0);
}
