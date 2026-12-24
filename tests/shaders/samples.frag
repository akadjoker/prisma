#version 450

layout(set = 1, binding = 3) uniform sampler2DMS uImage;

layout(location = 0) out vec4 oColor;

// Red: the mean of the samples. Green: whether they differ. Blue: the first one.
void main()
{
    ivec2 texel = ivec2(gl_FragCoord.xy);
    float first = texelFetch(uImage, texel, 0).r;
    float sum = first;
    float low = first;
    float high = first;
    for (int i = 1; i < 4; ++i)
    {
        float value = texelFetch(uImage, texel, i).r;
        sum += value;
        low = min(low, value);
        high = max(high, value);
    }
    oColor = vec4(sum * 0.25, high > low ? 1.0 : 0.0, first, 1.0);
}
