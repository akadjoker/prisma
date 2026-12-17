#version 450

layout(constant_id = 1) const float kRed = 0.0;
layout(constant_id = 2) const int kGreen = 254;
layout(constant_id = 3) const uint kBlue = 0u;
layout(constant_id = 4) const bool kOn = true;

layout(location = 0) out vec4 oColor;

void main()
{
    oColor = kOn ? vec4(kRed, float(kGreen + 1) / 255.0, float(kBlue) / 255.0, 1.0) : vec4(0.0);
}
