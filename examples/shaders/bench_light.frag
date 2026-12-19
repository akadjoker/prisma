#version 450

layout(location = 0) in vec2 vUv;

layout(set = 0, binding = 2, std140) uniform Lights
{
    vec4 uPosition[64];
    vec4 uColor[64];
};

layout(set = 1, binding = 3) uniform sampler2D uAlbedo;
layout(set = 1, binding = 4) uniform sampler2D uNormal;
layout(set = 1, binding = 5) uniform sampler2D uMaterial;
layout(set = 1, binding = 6) uniform sampler2D uDepth;

layout(location = 0) out vec4 oColor;

void main()
{
    const vec4 albedo = texture(uAlbedo, vUv);
    const vec3 normal = texture(uNormal, vUv).xyz;
    const vec4 material = texture(uMaterial, vUv);
    const float depth = texture(uDepth, vUv).r;
    const vec3 surface = vec3(vUv * 2.0 - 1.0, depth);
    vec3 color = albedo.rgb * 0.08;
    for (int i = 0; i < 64; ++i)
    {
        const vec3 toLight = uPosition[i].xyz - surface;
        const float distanceToLight = length(toLight);
        const float falloff = max(1.0 - distanceToLight / uPosition[i].w, 0.0);
        const float facing = max(dot(normal, toLight / max(distanceToLight, 0.0001)), 0.0);
        color += albedo.rgb * uColor[i].rgb * (facing * falloff * falloff * (0.5 + material.r));
    }
    oColor = vec4(color * step(0.0001, albedo.a), 1.0);
}
