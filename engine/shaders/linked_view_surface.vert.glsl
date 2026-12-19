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

// Vertices snap to a sixteenth of a pixel, which moves an edge by up to a sixteenth (a thirty-second
// along each axis). The cut under the surface does not move, so the surface grows by twice that bound:
// a pixel the snap fails to cover shows the clear colour.
const float kPixelsPastTheEdge = 0.125;

// A direction from the eye as pixels from the screen's centre, before the divide by z.
vec3 ScreenPoint(vec4 clip)
{
    return vec3(clip.xy * 0.5 / Push.InverseExtent, clip.w);
}

// How much of the half extent `across` the rectangle grows by so that the edge through `corner` along
// `edge` moves out by kPixelsPastTheEdge: 0 to 1, where 1 doubles that half extent.
// Growing by all of `across` moves the edge by pixelsToFarSide pixels, which is
// farSideScaled / (corner.z * edgeScale); the growth wanted is the pixels wanted over those.
float GrowthPastEdge(vec3 corner, vec3 across, vec3 edge)
{
    const float farSideScaled = abs(dot(corner, cross(across, edge)));
    const float edgeScale = length(edge.xy * corner.z - corner.xy * edge.z);
    const float wantedScaled = kPixelsPastTheEdge * max(corner.z, 0.0) * edgeScale;
    return wantedScaled < farSideScaled ? wantedScaled / farSideScaled : 1.0;
}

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
    const vec3 right = ScreenPoint(Push.EyeRelativeViewProjection * vec4(InRight, 0.0));
    const vec3 up = ScreenPoint(Push.EyeRelativeViewProjection * vec4(InUp, 0.0));
    const vec3 at = ScreenPoint(WorldClipPosition(Push.EyeRelativeViewProjection, Push.Eye.xyz,
                                                  InOrigin + InRight * x + InUp * y));
    const float rightScale = x * (1.0 + GrowthPastEdge(at, right, up));
    const float upScale = y * (1.0 + GrowthPastEdge(at, up, right));
    gl_Position = WorldClipPosition(Push.EyeRelativeViewProjection, Push.Eye.xyz,
                                    InOrigin + InRight * rightScale + InUp * upScale);
}
