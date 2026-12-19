#version 450
#extension GL_GOOGLE_include_directive : require

#include "mesh_view.glsli"
#include "mesh_position.glsli"

// Only what the mask reads: the position and facing an opening cuts by, and the UV an
// alpha cutout samples.

layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec2 inUv0;

layout(location = 0) out vec3 outWorldNormal;
layout(location = 1) out vec2 outUv0;
layout(location = 2) out vec3 outWorldPos;

void main()
{
    outUv0 = inUv0;
    mat4 world = InstanceWorld();
    vec4 worldPosition = world * vec4(inPosition, 1.0);
    outWorldNormal = MeshWorldNormal(mat3(world), inNormal);
    outWorldPos = worldPosition.xyz;
    WriteClipDistance(worldPosition);
    gl_Position = MeshClipPosition(worldPosition);
}
