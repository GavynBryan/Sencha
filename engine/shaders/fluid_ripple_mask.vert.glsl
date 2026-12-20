#version 450

// A fluid's level top seen from straight above, marking where a FluidRippleMap has water.

layout(location = 0) in vec3 inPosition;

// MaskPush in FluidRippleMask.cpp: rows that take a mesh position to its place on the mask, from -1 to 1.
layout(push_constant) uniform MaskPC {
    vec4 placeU;
    vec4 placeV;
} pc;

void main()
{
    vec4 position = vec4(inPosition, 1.0);
    gl_Position = vec4(dot(pc.placeU, position), dot(pc.placeV, position), 0.5, 1.0);
}
