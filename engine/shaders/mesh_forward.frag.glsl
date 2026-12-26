#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require

#include "mesh_view.glsli"
#include "shadow_sampling.glsli"
#include "probe_sampling.glsli"
#include "reflection_sampling.glsli"
#include "mesh_material.glsli"
#include "lighting.glsli"
#include "standard_lighting.glsli"
#include "mesh_clip_fragment.glsli"

layout(location = 0) out vec4 outColor;

void main()
{
    DiscardBehindClipPlane();
    DiscardInsideOpenings();
    vec4 baseColor = SampleBaseColor();
    if (MATERIAL_ALPHA_MASK && baseColor.a < pushData.AlphaCutoff)
        discard;
    vec3 emission = ResolveEmission();

    if (MATERIAL_UNLIT)
    {
        outColor = MeshOutput(baseColor.rgb, emission, baseColor.a);
        return;
    }

    outColor = MeshOutput(StandardLighting(SurfaceOfMaterial(baseColor.rgb)), emission, baseColor.a);
}
