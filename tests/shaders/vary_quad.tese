#version 450

layout(quads, equal_spacing, ccw) in;

layout(location = 0) in vec4 tColor[];
layout(location = 0) out vec4 vColor;

void main()
{
    vec2 t = gl_TessCoord.xy;
    gl_Position = mix(mix(gl_in[0].gl_Position, gl_in[1].gl_Position, t.x),
            mix(gl_in[3].gl_Position, gl_in[2].gl_Position, t.x), t.y);
    vColor = mix(mix(tColor[0], tColor[1], t.x), mix(tColor[3], tColor[2], t.x), t.y);
}
