#version 450
#extension GL_GOOGLE_include_directive : require

#include "fullscreen_triangle.glsli"

// Fullscreen triangle behind the preview mesh. vUv covers [0,1] across the
// visible target.
layout(location = 0) out vec2 vUv;

void main()
{
    vUv = FullscreenTriangleUv();
    gl_Position = FullscreenTrianglePosition(vUv);
}
