#version 450

struct Particle
{
    vec2 position;
    vec2 velocity;
};

struct ParticleDensity
{
    float density;
};

layout(set = 2, binding = 0, std430) readonly buffer ParticlesROBlock
{
    Particle ParticlesRO[];
};

layout(set = 2, binding = 1, std430) readonly buffer ParticleDensityROBlock
{
    ParticleDensity ParticleDensityRO[];
};

layout(location = 0) out vec2 vPosition;
layout(location = 1) out vec4 vColor;

const vec4 Rainbow[5] = vec4[5](vec4(1.0, 0.0, 0.0, 1.0), vec4(1.0, 1.0, 0.0, 1.0), vec4(0.0, 1.0, 0.0, 1.0), vec4(0.0, 1.0, 1.0, 1.0), vec4(0.0, 0.0, 1.0, 1.0));

vec4 VisualizeNumber(float n)
{
    return mix(Rainbow[int(floor(n * 4.0))], Rainbow[int(ceil(n * 4.0))], fract(n * 4.0));
}

vec4 VisualizeNumber(float n, float lower, float upper)
{
    return VisualizeNumber(clamp((n - lower) / (upper - lower), 0.0, 1.0));
}

void main()
{
    uint ID = uint(gl_VertexIndex);
    vPosition = ParticlesRO[ID].position;
    vColor = VisualizeNumber(ParticleDensityRO[ID].density, 1000.0, 2000.0);
}
