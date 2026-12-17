#version 450

layout(push_constant) uniform FragmentPush
{
    layout(offset = 4) float uRed;
    int uGreen;
    uint uBlue;
    bool uOn;
} fragmentPush;

layout(location = 0) out vec4 oColor;

void main()
{
    oColor = fragmentPush.uOn ? vec4(fragmentPush.uRed, float(fragmentPush.uGreen + 1) / 255.0,
                                     float(fragmentPush.uBlue) / 255.0, 1.0)
                              : vec4(0.0);
}
