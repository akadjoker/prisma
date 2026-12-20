#version 450

layout(location = 0) in vec2 vUv;

layout(set = 1, binding = 3) uniform sampler2D uTexture;

layout(push_constant) uniform Layer
{
    float uTintR;
    float uTintG;
    float uTintB;
    float uAlpha;
    float uOffsetU;
    float uOffsetV;
    float uScale;
} layer;

layout(location = 0) out vec4 oColor;

void main()
{
    const vec3 color = texture(uTexture, vUv * layer.uScale + vec2(layer.uOffsetU, layer.uOffsetV)).rgb;
    oColor = vec4(color * vec3(layer.uTintR, layer.uTintG, layer.uTintB), layer.uAlpha);
}
