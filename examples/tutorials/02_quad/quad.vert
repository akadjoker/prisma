#version 450

// One vertex of the buffer: the locations match the attributes of the pipeline.
layout(location = 0) in vec2 aPosition;
layout(location = 1) in vec3 aColor;

layout(location = 0) out vec3 vColor;

void main()
{
    vColor = aColor;
    // x goes from -1 (left) to 1 (right), y from -1 (bottom) to 1 (top).
    gl_Position = vec4(aPosition, 0.0, 1.0);
}
