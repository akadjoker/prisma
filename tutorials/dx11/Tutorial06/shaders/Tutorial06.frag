#version 450

layout(location = 0) in vec3 vNorm;

layout(set = 0, binding = 0, std140) uniform ConstantBuffer
{
    mat4 World;
    mat4 View;
    mat4 Projection;
    vec4 vLightDir[2];
    vec4 vLightColor[2];
    vec4 vOutputColor;
};

layout(location = 0) out vec4 oColor;

void main()
{
    vec4 finalColor = vec4(0.0);
    for (int i = 0; i < 2; i++)
    {
        finalColor += clamp(dot(vLightDir[i].xyz, vNorm) * vLightColor[i], 0.0, 1.0);
    }
    finalColor.a = 1.0;
    oColor = finalColor;
}
