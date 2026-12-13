#version 450
#extension GL_GOOGLE_include_directive : require

layout(set = 0, binding = 0) uniform ShadowFrame
{
    mat4 ViewProjection;
} frame;

#include "mesh_instance.glsli"

void main()
{
    mat4 world = InstanceWorld();
    WriteClipDistance(world * vec4(inPosition, 1.0));
    gl_Position = frame.ViewProjection * world * vec4(inPosition, 1.0);
}
