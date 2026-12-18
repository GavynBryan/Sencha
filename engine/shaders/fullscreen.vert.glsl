#version 450
#extension GL_GOOGLE_include_directive : require

#include "fullscreen_triangle.glsli"

// Shared by every FullscreenPass.
layout(location = 0) out vec2 vUv;

void main()
{
    vUv = FullscreenTriangleUv();
    gl_Position = FullscreenTrianglePosition(vUv);
}
