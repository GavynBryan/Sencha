#version 450

// One FluidDip (render/FluidImpulses.h) added to the waves on fluids. As much rises around it as sinks
// in it, so a pool is left at its level.

layout(location = 0) out vec2 outState;

// DipPush in FluidRippleMapPass.cpp. Texels, and metres deep.
layout(push_constant) uniform DipPC {
    vec2 centre;
    float radius;
    float depth;
} pc;

void main()
{
    vec2 outward = (gl_FragCoord.xy - pc.centre) / pc.radius;
    float squared = dot(outward, outward);
    outState = vec2(-pc.depth * (1.0 - squared) * exp(-squared), 0.0);
}
