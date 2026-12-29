#version 450
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference_uvec2 : require

layout(vertices = 3) out;

layout(buffer_reference, std430, buffer_reference_align = 4) buffer Values
{
    uint values[];
};

layout(push_constant) uniform AddressPush
{
    uint uTargetLow;
    uint uTargetHigh;
    uint uAdd;
} addressPush;

void writeAll()
{
    Values target = Values(uvec2(addressPush.uTargetLow, addressPush.uTargetHigh));
    for (uint i = 0u; i < 64u; ++i) target.values[i] = i + addressPush.uAdd;
}

void main()
{
    if (gl_InvocationID == 0) writeAll();
    gl_TessLevelOuter[0] = 1.0;
    gl_TessLevelOuter[1] = 1.0;
    gl_TessLevelOuter[2] = 1.0;
    gl_TessLevelInner[0] = 1.0;
}
