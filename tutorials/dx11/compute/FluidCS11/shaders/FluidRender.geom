#version 450

layout(points) in;
layout(triangle_strip, max_vertices = 4) out;

layout(set = 0, binding = 0, std140) uniform cbRenderConstants
{
    mat4 g_mViewProjection;
    float g_fParticleSize;
};

const vec2 g_positions[4] = vec2[4](vec2(-1.0, 1.0), vec2(1.0, 1.0), vec2(-1.0, -1.0), vec2(1.0, -1.0));
const vec2 g_texcoords[4] = vec2[4](vec2(0.0, 1.0), vec2(1.0, 1.0), vec2(0.0, 0.0), vec2(1.0, 0.0));

layout(location = 0) in vec2 gPosition[];
layout(location = 1) in vec4 gColor[];

layout(location = 0) out vec4 vColor;
layout(location = 1) out vec2 vTexcoord;

void main()
{
    for (int i = 0; i < 4; i++)
    {
        vec4 position = vec4(gPosition[0], 0.0, 1.0) + g_fParticleSize * vec4(g_positions[i], 0.0, 0.0);
        gl_Position = position * g_mViewProjection;
        vColor = gColor[0];
        vTexcoord = g_texcoords[i];
        EmitVertex();
    }
    EndPrimitive();
}
