#version 450
#extension GL_GOOGLE_include_directive : require

#include "fullscreen_triangle.glsli"

// Fullscreen triangle covering the viewport rect (clipped by the scissor the editor
// sets per viewport). vUv.y runs 0 at the top edge to 1 at the bottom for the
// vertical backdrop gradient.
layout(location = 0) out vec2 vUv;

void main()
{
    vUv = FullscreenTriangleUv();
    gl_Position = FullscreenTrianglePosition(vUv);
}
