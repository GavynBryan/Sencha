#version 450
#extension GL_GOOGLE_include_directive : require

#include "eye_relative_position.glsli"

// Solid brush preview: world-space lit checker driven by the per-face UV
// projection, so resizing a brush visibly keeps texel density constant.

layout(push_constant) uniform PushConstants {
    mat4 EyeRelativeViewProjection;
    vec4 Eye;
} Push;

layout(location = 0) in vec3 InPosition; // world space
layout(location = 1) in vec3 InNormal;   // world space
layout(location = 2) in vec2 InUv;       // computed from the UV projection
layout(location = 3) in vec4 InTint;     // per-material tint

layout(location = 0) out vec3 OutNormal;
layout(location = 1) out vec2 OutUv;
layout(location = 2) out vec4 OutTint;

void main()
{
    gl_Position = WorldClipPosition(Push.EyeRelativeViewProjection, Push.Eye.xyz, InPosition);
    OutNormal = InNormal;
    OutUv = InUv;
    OutTint = InTint;
}
