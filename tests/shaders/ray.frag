#version 460
#extension GL_EXT_ray_query : require

layout(set = 5, binding = 1) uniform accelerationStructureEXT scene;

layout(location = 0) out vec4 oColor;

void main()
{
    const vec2 p = gl_FragCoord.xy / vec2(320.0, 240.0) * 2.0 - 1.0;
    rayQueryEXT query;
    rayQueryInitializeEXT(query, scene, gl_RayFlagsOpaqueEXT, 0xFF, vec3(p, -1.0), 0.0,
            vec3(0.0, 0.0, 1.0), 10.0);
    while (rayQueryProceedEXT(query))
    {
    }
    const bool hit =
            rayQueryGetIntersectionTypeEXT(query, true) != gl_RayQueryCommittedIntersectionNoneEXT;
    const float id = hit ? float(rayQueryGetIntersectionInstanceCustomIndexEXT(query, true)) : 0.0;
    oColor = hit ? vec4(id / 255.0, 1.0, 0.0, 1.0) : vec4(0.0, 0.0, 0.0, 1.0);
}
