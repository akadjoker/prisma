#version 450

layout(triangles, equal_spacing, ccw) in;

layout(location = 0) in vec4 tColor[];
layout(location = 0) out vec4 vColor;
layout(location = 1) out vec4 vUnread;

void main()
{
    vec3 t = gl_TessCoord;
    gl_Position = t.x * gl_in[0].gl_Position + t.y * gl_in[1].gl_Position + t.z * gl_in[2].gl_Position;
    vColor = t.x * tColor[0] + t.y * tColor[1] + t.z * tColor[2];
    vUnread = vec4(t, 1.0);
}
