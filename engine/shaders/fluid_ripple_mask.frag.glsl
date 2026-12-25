#version 450

layout(location = 0) out float outIsWater;

// MaskPush in FluidRippleMask.cpp.
layout(push_constant) uniform MaskPC {
    layout(offset = 32) float isWater;
} pc;

void main()
{
    outIsWater = pc.isWater;
}
