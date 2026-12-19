// Ported from DirectX SDK Samples 2DQuadShaders.hlsl (MIT, Microsoft)
#version 450

layout(location = 0) out vec2 vTex;

void main()
{
    uint pos = uint(gl_VertexIndex);
    vec4 outPos;
    outPos.y = -1.0 + float(pos % 2u) * 2.0;
    outPos.x = -1.0 + float(pos / 2u) * 2.0;
    outPos.z = 0.5;
    outPos.w = 1.0;
    vTex.x = float(pos / 2u);
    vTex.y = float(pos % 2u);
    gl_Position = outPos;
}
