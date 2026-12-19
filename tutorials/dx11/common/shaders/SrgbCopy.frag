#version 450

layout(set = 1, binding = 0) uniform sampler2D uScene;

layout(location = 0) in vec2 vUv;

layout(location = 0) out vec4 oColor;

vec3 EncodeSrgb(vec3 linearColor)
{
    vec3 low = linearColor * 12.92;
    vec3 high = 1.055 * pow(linearColor, vec3(1.0 / 2.4)) - 0.055;
    return mix(low, high, greaterThan(linearColor, vec3(0.0031308)));
}

void main()
{
    vec4 scene = texelFetch(uScene, ivec2(vUv * vec2(textureSize(uScene, 0))), 0);
    oColor = vec4(EncodeSrgb(scene.rgb), scene.a);
}
