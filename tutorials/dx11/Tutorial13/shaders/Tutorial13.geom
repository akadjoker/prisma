#version 450

layout(triangles) in;
layout(triangle_strip, max_vertices = 12) out;

layout(set = 0, binding = 1, std140) uniform cbChangesEveryFrame
{
    mat4 World;
    mat4 View;
    mat4 Projection;
    float Time;
};

layout(set = 0, binding = 2, std140) uniform cbUserChanges
{
    float Explode;
};

layout(location = 0) in vec3 gNorm[];
layout(location = 1) in vec2 gTex[];

layout(location = 0) out vec3 vNorm;
layout(location = 1) out vec2 vTex;

void main()
{
    vec4 outPos;
    vec3 faceEdgeA = (gl_in[1].gl_Position - gl_in[0].gl_Position).xyz;
    vec3 faceEdgeB = (gl_in[2].gl_Position - gl_in[0].gl_Position).xyz;
    vec3 faceNormal = normalize(cross(faceEdgeA, faceEdgeB));
    vec3 ExplodeAmt = faceNormal * Explode;

    vec3 centerPos = (gl_in[0].gl_Position.xyz + gl_in[1].gl_Position.xyz + gl_in[2].gl_Position.xyz) / 3.0;
    vec2 centerTex = (gTex[0] + gTex[1] + gTex[2]) / 3.0;
    centerPos += faceNormal * Explode;

    for (int i = 0; i < 3; i++)
    {
        outPos = gl_in[i].gl_Position + vec4(ExplodeAmt, 0.0);
        outPos = outPos * View;
        outPos = outPos * Projection;
        gl_Position = outPos;
        vNorm = gNorm[i];
        vTex = gTex[i];
        EmitVertex();

        int iNext = (i + 1) % 3;
        outPos = gl_in[iNext].gl_Position + vec4(ExplodeAmt, 0.0);
        outPos = outPos * View;
        outPos = outPos * Projection;
        gl_Position = outPos;
        vNorm = gNorm[iNext];
        vTex = gTex[iNext];
        EmitVertex();

        outPos = vec4(centerPos, 1.0) + vec4(ExplodeAmt, 0.0);
        outPos = outPos * View;
        outPos = outPos * Projection;
        gl_Position = outPos;
        vNorm = faceNormal;
        vTex = centerTex;
        EmitVertex();

        EndPrimitive();
    }

    for (int i = 2; i >= 0; i--)
    {
        outPos = gl_in[i].gl_Position + vec4(ExplodeAmt, 0.0);
        outPos = outPos * View;
        outPos = outPos * Projection;
        gl_Position = outPos;
        vNorm = -gNorm[i];
        vTex = gTex[i];
        EmitVertex();
    }
    EndPrimitive();
}
