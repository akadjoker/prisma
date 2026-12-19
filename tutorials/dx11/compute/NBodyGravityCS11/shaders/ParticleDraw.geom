#version 450

layout(points) in;
layout(triangle_strip, max_vertices = 4) out;

layout(set = 0, binding = 0, std140, row_major) uniform cb0
{
    mat4 g_mWorldViewProj;
    mat4 g_mInvView;
};

const float g_fParticleRad = 10.0;

const vec3 g_positions[4] = vec3[4](vec3(-1.0, 1.0, 0.0), vec3(1.0, 1.0, 0.0), vec3(-1.0, -1.0, 0.0), vec3(1.0, -1.0, 0.0));

const vec2 g_texcoords[4] = vec2[4](vec2(0.0, 0.0), vec2(1.0, 0.0), vec2(0.0, 1.0), vec2(1.0, 1.0));

layout(location = 0) in vec3 gPos[];
layout(location = 1) in vec4 gColor[];

layout(location = 0) out vec2 vTex;
layout(location = 1) out vec4 vColor;

void main()
{
    for (int i = 0; i < 4; i++)
    {
        vec3 position = g_positions[i] * g_fParticleRad;
        position = position * mat3(g_mInvView) + gPos[0];
        gl_Position = vec4(position, 1.0) * g_mWorldViewProj;

        vColor = gColor[0];
        vTex = g_texcoords[i];
        EmitVertex();
    }
    EndPrimitive();
}
