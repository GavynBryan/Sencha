#version 450
#extension GL_GOOGLE_include_directive : require

#include "eye_relative_position.glsli"

layout(push_constant) uniform PushConstants {
    mat4 EyeRelativeViewProjection;
    vec4 Eye;
} Push;

layout(location = 0) in vec3 InPosition;
layout(location = 1) in vec4 InColor;

layout(location = 0) out vec4 OutColor;

void main()
{
    gl_Position = WorldClipPosition(Push.EyeRelativeViewProjection, Push.Eye.xyz, InPosition);
    OutColor = InColor;
}
