#version 450

layout(location = 0) in vec2 vUv;

layout(set = 1, binding = 3) uniform usampler2D uValues;

layout(location = 0) out vec4 oColor;

void main()
{
    oColor = texture(uValues, vUv).r == 7u ? vec4(0.0, 1.0, 0.0, 1.0) : vec4(1.0, 0.0, 0.0, 1.0);
}
