#version 450
#extension GL_GOOGLE_include_directive : require

#include "eye_relative_position.glsli"

// The aperture's rectangle, or the whole screen for an eye in the opening; one
// instance per aperture. docs/renderer/linked-views.md, "The surface".

layout(push_constant) uniform SurfacePush
{
    mat4 EyeRelativeViewProjection;
    vec4 Eye;
    vec2 InverseExtent;
    float ArithmeticMargin;
    float FixedPointMargin;
} Push;

layout(location = 0) in vec3 InOrigin;
layout(location = 1) in uint InTarget;
layout(location = 2) in vec3 InRight;
layout(location = 3) in vec4 InColor;
layout(location = 4) in vec3 InUp;
layout(location = 5) in uint InShape;
layout(location = 6) in vec3 InScreenLine;

layout(location = 0) flat out uint OutTarget;
layout(location = 1) flat out vec4 OutColor;
layout(location = 2) flat out vec3 OutScreenLine;

// Corner bits: 1 right, 2 up. Counter-clockwise from the front, where the
// frame's right is on the viewer's left.
const int kCorners[6] = int[6](0, 3, 1, 0, 2, 3);

const uint kShapeScreenBehindPlane = 1u;

void main()
{
    const int corner = kCorners[gl_VertexIndex];
    const float x = (corner & 1) != 0 ? 1.0 : -1.0;
    const float y = (corner & 2) != 0 ? 1.0 : -1.0;

    OutTarget = InTarget;
    OutColor = InColor;
    OutScreenLine = InScreenLine;
    if (InShape == kShapeScreenBehindPlane)
    {
        gl_Position = vec4(x, y, NEAR_PLANE_DEPTH, 1.0);
        return;
    }
    const vec3 world = InOrigin + InRight * x + InUp * y;
    gl_Position = WorldClipPosition(Push.EyeRelativeViewProjection, Push.Eye.xyz, world);
    const float arithmetic = Push.ArithmeticMargin
                          * ClipDepthTermsSize(Push.EyeRelativeViewProjection, world - Push.Eye.xyz);
    gl_Position.z += TOWARD_EYE * (arithmetic + Push.FixedPointMargin * gl_Position.w);
}
