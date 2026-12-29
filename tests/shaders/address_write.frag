#version 450
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference_uvec2 : require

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

layout(location = 0) out vec4 oColor;

void main()
{
    Values target = Values(uvec2(addressPush.uTargetLow, addressPush.uTargetHigh));
    const uint i = uint(gl_FragCoord.x);
    if (i < 64u) target.values[i] = i + addressPush.uAdd;
    oColor = vec4(1.0);
}
