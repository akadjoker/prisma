#version 450

layout(location = 0) in vec2 aPosition;

// Only declared here, as by an include that two stages share; shadow.frag reads it.
layout(set = 1, binding = 3) uniform sampler2DShadow uTexture;

layout(location = 0) out vec2 vUv;

void main()
{
    vUv = aPosition * 0.5 + 0.5;
    gl_Position = vec4(aPosition, 0.5, 1.0);
}
