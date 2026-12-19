// Ported from DirectX SDK Samples RenderVarianceShadow.hlsl (MIT, Microsoft)
#version 450

layout(location = 0) out vec2 oColor;

void main()
{
    vec2 rt;
    rt.x = gl_FragCoord.z;
    rt.y = rt.x * rt.x;
    oColor = rt;
}
