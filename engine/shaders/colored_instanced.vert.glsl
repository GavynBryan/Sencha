#version 450
#extension GL_GOOGLE_include_directive : require

#include "eye_relative_position.glsli"

// The vertices are one mesh in its own frame, and each instance carries the
// model matrix of one placement of it, so a mesh repeated hundreds of times
// uploads its vertices once per frame.

layout(push_constant) uniform PushConstants {
    mat4 EyeRelativeViewProjection;
    vec4 Eye;
} Push;

layout(location = 0) in vec3 InPosition;
layout(location = 1) in vec4 InColor;
// Row-major model matrix, one row per attribute (binding 1, per instance).
layout(location = 2) in vec4 InModelRow0;
layout(location = 3) in vec4 InModelRow1;
layout(location = 4) in vec4 InModelRow2;
layout(location = 5) in vec4 InModelRow3;

layout(location = 0) out vec4 OutColor;

void main()
{
    const vec4 local = vec4(InPosition, 1.0);
    const vec3 world = vec3(dot(InModelRow0, local), dot(InModelRow1, local), dot(InModelRow2, local));
    gl_Position = WorldClipPosition(Push.EyeRelativeViewProjection, Push.Eye.xyz, world);
    OutColor = InColor;
}
