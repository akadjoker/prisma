#version 450

layout(location = 0) in vec2 vUv;

// Textures live in descriptor set 1; binding is the slot given to bindTexture.
layout(set = 1, binding = 0) uniform sampler2D uTexture;

layout(location = 0) out vec4 oColor;

void main()
{
    oColor = texture(uTexture, vUv);
}
