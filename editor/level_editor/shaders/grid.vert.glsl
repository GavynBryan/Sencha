#version 450
#extension GL_GOOGLE_include_directive : require

#include "eye_relative_position.glsli"

layout(push_constant) uniform GridPC {
    mat4 eyeRelativeViewProj;
    vec3 centerFromEye;
    float halfExtent;
    vec3 axisU;
    float spacing;
    vec3 axisV;
    float subdivSpacing;
    vec3 gridForward;
    float fadeEnd;
    vec3 originFromEye;  // unused here; matches the fragment push-constant layout
    float pad0;
    vec4 style;          // unused here; matches the fragment push-constant layout
} pc;

layout(location = 0) out vec3 fragFromEye;

void main()
{
    // Two triangles covering a large quad on the grid plane.
    // Corners: (-1,-1),(1,-1),(1,1),(-1,-1),(1,1),(-1,1)
    int vi = gl_VertexIndex;
    float s = (vi == 1 || vi == 2 || vi == 4) ?  1.0 : -1.0;
    float t = (vi == 2 || vi == 4 || vi == 5) ?  1.0 : -1.0;

    vec3 fromEye = pc.centerFromEye
        + pc.axisU * (s * pc.halfExtent)
        + pc.axisV * (t * pc.halfExtent);

    fragFromEye = fromEye;
    gl_Position = ClipPositionFromEye(pc.eyeRelativeViewProj, fromEye);
}
