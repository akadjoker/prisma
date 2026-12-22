// A textured quad with a tint. Plain Direct3D 12 HLSL: v = 0 is the top of the picture.

cbuffer Settings : register(b0, space0)
{
    float4 tint;
};

Texture2D picture : register(t0, space1);
SamplerState pictureSampler : register(s0, space1);

struct Vertex
{
    float2 position : TEXCOORD0;
    float2 uv : TEXCOORD1;
};

struct Varyings
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

Varyings VSMain(Vertex input)
{
    Varyings output;
    output.position = float4(input.position, 0.0, 1.0);
    output.uv = input.uv;
    return output;
}

float4 PSMain(Varyings input) : SV_Target0
{
    return picture.Sample(pictureSampler, input.uv) * tint;
}
