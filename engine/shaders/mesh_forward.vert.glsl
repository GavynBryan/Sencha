#version 450
#extension GL_GOOGLE_include_directive : require

#include "mesh_vertex.glsli"

void main()
{
    WriteMeshVertex(InstanceWorld() * vec4(inPosition, 1.0));
}
