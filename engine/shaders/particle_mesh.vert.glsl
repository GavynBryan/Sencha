#version 450
#extension GL_GOOGLE_include_directive : require

#include "eye_relative_position.glsli"

// One mesh particle per instance: the mesh's vertex scaled, turned and placed
// by its ParticleMeshInstance (render/extract/ParticleExtraction.h).

layout(push_constant) uniform PushConstants {
    mat4 EyeRelativeViewProjection;
    vec4 Eye;
    vec4 AmbientSky;
    vec4 AmbientGround;
} Push;

layout(location = 0) in vec3 InPosition;
layout(location = 1) in vec3 InNormal;
layout(location = 2) in vec2 InUv;
layout(location = 3) in vec4 InPlaceScale;
layout(location = 4) in uvec2 InRotation;
// Square roots of linear RGB.
layout(location = 5) in vec4 InColor;
layout(location = 6) in uint InEmissiveTexture;

layout(location = 0) out vec3 OutNormal;
layout(location = 1) out vec2 OutUv;
layout(location = 2) out vec3 OutColor;
layout(location = 3) flat out float OutEmissive;
layout(location = 4) flat out uint OutTexture;

vec3 Turned(vec4 q, vec3 v)
{
    const vec3 t = 2.0 * cross(q.xyz, v);
    return v + q.w * t + cross(q.xyz, t);
}

void main()
{
    const vec4 q = normalize(vec4(unpackSnorm2x16(InRotation.x), unpackSnorm2x16(InRotation.y)));
    const vec3 world = InPlaceScale.xyz + Turned(q, InPosition * InPlaceScale.w);
    gl_Position = WorldClipPosition(Push.EyeRelativeViewProjection, Push.Eye.xyz, world);
    OutNormal = Turned(q, InNormal);
    OutUv = InUv;
    OutColor = InColor.rgb * InColor.rgb;
    OutEmissive = unpackHalf2x16(InEmissiveTexture & 0xFFFFu).x;
    OutTexture = (InEmissiveTexture >> 16) & 0xFFFu;
}
