#version 450

layout(location = 0) in vec4 vColor;
layout(location = 1) in vec3 vNormal;

layout(location = 0) out vec4 oAlbedo;
layout(location = 1) out vec4 oNormal;
layout(location = 2) out vec4 oMaterial;

void main()
{
    oAlbedo = vColor;
    oNormal = vec4(normalize(vNormal), 1.0);
    oMaterial = vec4(0.25 + 0.5 * vColor.g, vColor.b, 1.0, 1.0);
}
