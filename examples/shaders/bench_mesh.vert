#version 450

layout(location = 0) in vec2 aPosition;

layout(set = 0, binding = 2, std140) uniform Params
{
    vec4 uColor;
    vec4 uPlace;
    vec4 uAxes;
};

layout(location = 0) out vec4 vColor;

void main()
{
    const vec2 turned = vec2(aPosition.x * uAxes.x - aPosition.y * uAxes.y,
            aPosition.x * uAxes.y + aPosition.y * uAxes.x);
    vColor = uColor;
    gl_Position = vec4(uPlace.xy + turned * uPlace.zw, 0.0, 1.0);
}
