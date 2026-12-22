#version 450
#extension GL_GOOGLE_include_directive : require

#include "eye_relative_position.glsli"
#include "grid_push.glsli"

layout(location = 0) out vec3 fragFromEye;
layout(location = 1) out float fragAlongHeading;

void main()
{
    // Two triangles covering a large square on the grid plane, centred under the eye.
    // Corners: (-1,-1),(1,-1),(1,1),(-1,-1),(1,1),(-1,1)
    int vi = gl_VertexIndex;
    float s = (vi == 1 || vi == 2 || vi == 4) ?  1.0 : -1.0;
    float t = (vi == 2 || vi == 4 || vi == 5) ?  1.0 : -1.0;

    vec3 footFromEye = GridNormal() * pc.planeFromEye;
    vec3 fromEye = footFromEye
        + pc.axisU * (s * pc.reach)
        + pc.axisV * (t * pc.reach);

    fragFromEye = fromEye;
    fragAlongHeading = dot(fromEye - footFromEye, HeadingAlongGrid());
    gl_Position = ClipPositionFromEye(pc.eyeRelativeViewProj, fromEye);
}
