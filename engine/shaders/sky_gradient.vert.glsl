#version 450
#extension GL_GOOGLE_include_directive : require

#include "fullscreen_triangle.glsli"

// The clip position, for the fragment shader to turn back into a view direction.
layout(location = 0) out vec2 vNdc;

void main()
{
    gl_Position = FullscreenTrianglePosition(FullscreenTriangleUv());
    vNdc = gl_Position.xy;
}
