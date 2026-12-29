#version 450
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference_uvec2 : require

layout(triangles, equal_spacing, ccw) in;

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
    writeAll();
    gl_Position = vec4(0.0, 0.0, 0.5, 1.0);
}
