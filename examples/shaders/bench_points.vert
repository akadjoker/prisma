#version 450

layout(set = 2, binding = 0, std430) readonly buffer Particles
{
    vec4 uParticles[];
};

layout(location = 0) out vec4 vColor;

void main()
{
    const uint index = uint(gl_VertexIndex);
    const vec4 particle = uParticles[index];
    vColor = vec4(0.02 * float(1u + (index & 3u)), 0.03 * float(1u + ((index >> 2) & 3u)),
            0.04 * float(1u + ((index >> 4) & 3u)), 1.0);
    gl_Position = vec4(particle.xy, 0.0, 1.0);
    gl_PointSize = 1.0;
}
