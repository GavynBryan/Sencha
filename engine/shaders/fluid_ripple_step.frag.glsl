#version 450
#extension GL_GOOGLE_include_directive : require

// One step of the waves on fluids: each texel is pulled towards the height of those beside it.

#include "fluid_ripple_state.glsli"

layout(location = 0) out vec2 outState;

// What is left after a step, of any wave and of the difference between neighbours' movement: the
// second wears away waves too short for the texels to carry.
const float KEPT = 0.996;
const float SMOOTHING = 0.004;

// Texels from the map's edge over which waves are worn away, so that they do not turn back at it, and
// what is left of one after a step at the edge itself.
const float EDGE = 48.0;
const float KEPT_AT_EDGE = 0.85;

float KeptAt(ivec2 texel)
{
    ivec2 toEdge = min(texel, MAP_TEXELS - 1 - texel);
    float inside = clamp(float(min(toEdge.x, toEdge.y)) / EDGE, 0.0, 1.0);
    return KEPT * mix(KEPT_AT_EDGE, 1.0, inside * (2.0 - inside));
}

void main()
{
    ivec2 texel = ivec2(gl_FragCoord.xy);
    outState = vec2(0.0);
    if (!IsWater(texel))
        return;

    vec2 own = StateAt(texel);
    vec2 pull = -4.0 * own;
    for (int i = 0; i < BESIDE.length(); ++i)
        pull += StateBeside(texel + BESIDE[i], own);
    float moves = own.y + pc.stiffness * pull.x + SMOOTHING * pull.y;
    outState = KeptAt(texel) * vec2(own.x + moves, moves);
}
