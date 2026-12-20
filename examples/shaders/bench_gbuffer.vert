#version 450

layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec4 aPlace;
layout(location = 2) in vec4 aColor;

layout(push_constant) uniform Shape
{
    float uAspect;
} shape;

layout(location = 0) out vec4 vColor;
layout(location = 1) out vec3 vNormal;

void main()
{
    vColor = aColor;
    vNormal = aPosition;
    gl_Position = vec4(aPlace.xy + aPosition.xy * vec2(aPlace.w * shape.uAspect, aPlace.w),
            aPlace.z + aPosition.z * aPlace.w * 0.5, 1.0);
}
