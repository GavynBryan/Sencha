#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require

// The polished stage of a material without a shader of its own.

#include "mesh_view.glsli"
#include "shadow_sampling.glsli"
#include "probe_sampling.glsli"
#include "reflection_sampling.glsli"
#include "mesh_material.glsli"
#include "lighting.glsli"
#include "standard_lighting.glsli"
#include "scene_behind.glsli"
#include "scene_reflection.glsli"
#include "polished_surface.glsli"

layout(location = 0) out vec4 outColor;

void main()
{
    DiscardInsideOpenings();
    vec4 baseColor = SampleBaseColor();
    if (MATERIAL_ALPHA_MASK && baseColor.a < pushData.AlphaCutoff)
        discard;
    outColor = PolishedOutput(SurfaceOfMaterial(baseColor.rgb));
}
