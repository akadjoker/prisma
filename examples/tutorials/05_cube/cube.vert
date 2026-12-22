#version 450

layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec3 aColor;

// Uniform blocks live in descriptor set 0; binding is the slot given to bindUniformBuffer.
layout(set = 0, binding = 0, std140) uniform Scene
{
    mat4 uTransform;
};

layout(location = 0) out vec3 vColor;

void main()
{
    vColor = aColor;
    gl_Position = uTransform * vec4(aPosition, 1.0);
}
