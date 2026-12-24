#version 450
#extension GL_GOOGLE_include_directive : require

// Moves the corners of a fluid's level top up and down with its swell and with the waves that run over
// it. What floats, swims and looks goes by the level top itself, so the waves stay near it.

#include "mesh_vertex.glsli"
#include "fluid_surface.glsli"
#include "fluid_ripples.glsli"
#include "light_reach.glsli"

// Metres the eye is over the level top, below 0 under it.
layout(location = 7) flat out float outEyeAbove;
// How the swell leans the surface, to add to its unit normal.
layout(location = 8) out vec3 outSwellLean;
layout(location = 9) out vec3 outCornerDiffuse;

// kFluidWaveReach in render/EngineMaterialShaders.h: the bounds it is culled by allow no more.
const float WAVE_REACH = 0.25;

// Metres per second squared: how hard the swell is pulled level, and so how fast it runs.
const float SWELL_PULL = 9.8;
// Each wave of the swell: the way it runs, its length as a part of the longest and its share of the height.
const vec4 SWELL[4] = vec4[](vec4(0.80, 0.60, 1.00, 0.40), vec4(-0.55, 0.835, 0.71, 0.27),
                             vec4(0.96, -0.28, 0.53, 0.20), vec4(-0.28, -0.96, 0.37, 0.13));

// Metres across the surface from the eye: nearer than the first, no wave comes past it.
const float SETTLED_WITHIN = 0.5;
const float FREE_FROM = 3.0;
const float KEPT_FROM_EYE = 0.1;

struct Swell
{
    float Height;
    vec3 Lean;
};

Swell SwellAt(vec3 position, SurfaceAxes axes)
{
    vec2 at = vec2(dot(position, axes.U), dot(position, axes.V));
    float height = 0.0;
    vec2 slope = vec2(0.0);
    for (int i = 0; i < SWELL.length(); ++i)
    {
        float waveNumber = 6.2831853 / (SwellMetres() * SWELL[i].z);
        float angle = waveNumber * dot(SWELL[i].xy, at) - sqrt(SWELL_PULL * waveNumber) * frame.ViewPositionTime.w;
        float share = SwellHeight() * SWELL[i].w;
        height += share * sin(angle);
        slope += SWELL[i].xy * (share * waveNumber * cos(angle));
    }
    return Swell(height, -(axes.U * slope.x + axes.V * slope.y));
}

// How far a wave at `position` may stand off the level top. One between the eye and the fluid it is
// over would show it the wrong side of the surface.
float ReachAt(vec3 position, vec3 up, float eyeAbove)
{
    float across = length(frame.ViewPositionTime.xyz - position - up * eyeAbove);
    float besideEye = clamp(abs(eyeAbove) - KEPT_FROM_EYE, 0.0, WAVE_REACH);
    return mix(besideEye, WAVE_REACH, smoothstep(SETTLED_WITHIN, FREE_FROM, across));
}

// What falls on the surface from every light that is lit at its corners.
vec3 CornerDiffuse(vec3 position, vec3 normal)
{
    vec3 diffuse = vec3(0.0);
    uint count = min(frame.LightCount, MAX_LIGHTS);
    for (uint i = 0u; i < count; ++i)
    {
        GpuLight light = frame.Lights[i];
        CONTINUE_UNLESS_LIGHT_LIVE(light, false);
        CONTINUE_UNLESS_LIGHT_IN_RANGE(light, position)
        if (!IsLitAtCorners(light))
            continue;
        ArrivingLight arriving = LightArriving(light, position);
        diffuse += arriving.Radiance * WrappedDiffuse(dot(normal, arriving.Toward), 0.0);
    }
    return diffuse;
}

void main()
{
    mat4 world = InstanceWorld();
    vec3 level = (world * vec4(inPosition, 1.0)).xyz;
    vec3 up = MeshWorldNormal(mat3(world), inNormal);
    outEyeAbove = dot(frame.ViewPositionTime.xyz - level, up);

    Swell swell = SwellAt(level, AxesOf(up));
    outSwellLean = swell.Lean;
    float reach = ReachAt(level, up, outEyeAbove);
    float height = clamp(swell.Height + HeightOfRipples(level), -reach, reach);
    vec3 position = level + up * height;
    outCornerDiffuse = CornerDiffuse(position, normalize(up + swell.Lean));
    WriteMeshVertex(vec4(position, 1.0));
}
