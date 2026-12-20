#version 450
#extension GL_GOOGLE_include_directive : require

// A FluidRippleMap (render/FluidRippleMap.h), from the waves on fluids as the frame finds them: how far
// they lean a level surface along each of the map's axes, and how many metres they lift it.

#include "fluid_ripple_state.glsli"

layout(location = 0) out vec4 outLeanHeight;

float HeightOf(vec2 state)
{
    return pc.shown * (state.x - pc.yetToMove * state.y);
}

// The height goes on past the edge of the water, for a surface that samples across it.
float HeightAcrossEdge(ivec2 texel)
{
    float sum = 0.0;
    float found = 0.0;
    for (int i = 0; i < BESIDE.length(); ++i)
    {
        if (!IsWater(texel + BESIDE[i]))
            continue;
        sum += HeightOf(StateAt(texel + BESIDE[i]));
        found += 1.0;
    }
    return sum / max(found, 1.0);
}

void main()
{
    ivec2 texel = ivec2(gl_FragCoord.xy);
    if (!IsWater(texel))
    {
        outLeanHeight = vec4(0.0, 0.0, HeightAcrossEdge(texel), 0.0);
        return;
    }
    vec2 own = StateAt(texel);
    float beside[4];
    for (int i = 0; i < BESIDE.length(); ++i)
        beside[i] = HeightOf(StateBeside(texel + BESIDE[i], own));
    vec2 lean = vec2(beside[1] - beside[0], beside[3] - beside[2]) / (2.0 * TEXEL_METRES);
    outLeanHeight = vec4(lean, HeightOf(own), 0.0);
}
