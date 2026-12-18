#version 450
#extension GL_GOOGLE_include_directive : require

// Compiles only while every include that takes the depth convention can share one shader.
#include "mesh_view.glsli"
#include "eye_relative_position.glsli"
#include "shadow_sampling.glsli"
#include "fullscreen_triangle.glsli"

void main()
{
    gl_Position = FullscreenTrianglePosition(FullscreenTriangleUv());
}
