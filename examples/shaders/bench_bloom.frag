#version 450

layout(location = 0) in vec2 vUv;

layout(set = 1, binding = 3) uniform sampler2D uLit;

layout(location = 0) out vec4 oColor;

void main()
{
    const vec3 color = textureLod(uLit, vUv, 0.0).rgb + textureLod(uLit, vUv, 3.0).rgb * 0.5 +
                       textureLod(uLit, vUv, 5.0).rgb * 0.5;
    oColor = vec4(color / (color + vec3(1.0)), 1.0);
}
