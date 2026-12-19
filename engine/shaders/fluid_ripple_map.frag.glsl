#version 450

// One ring of a FluidRippleMap (render/FluidRippleMap.h), added to what the others drew: how far it
// leans a level surface along each of the map's axes.

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec2 outLean;

// RipplePush in FluidRippleMapPass.cpp. Metres, and radians a metre.
layout(push_constant) uniform RipplePC {
    vec2 centre;
    float front;
    float halfWidth;
    float slope;
    float waveNumber;
    float mapMetres;
} pc;

void main()
{
    vec2 outward = vUv * pc.mapMetres - pc.centre;
    float radius = length(outward);
    float behind = radius - pc.front;
    float across = behind / pc.halfWidth;
    float fades = max(1.0 - across * across, 0.0);
    float slope = pc.slope * fades * fades * cos(behind * pc.waveNumber);
    // A wave's own length from the centre, it has no one way to lean.
    outLean = outward * (-slope / max(radius, 1.0 / pc.waveNumber));
}
