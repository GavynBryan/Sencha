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

    vec3 orm = SampleOrm();
    LitSurface surface;
    surface.BaseColor = baseColor.rgb;
    surface.GeometricNormal = normalize(inWorldNormal);
    surface.Normal = ResolveWorldNormal(surface.GeometricNormal);
    surface.Occlusion = clamp(orm.r, 0.0, 1.0);
    surface.Roughness = clamp(pushData.RoughnessFactor * orm.g, 0.0, 1.0);
    surface.Metallic = clamp(pushData.MetallicFactor * orm.b, 0.0, 1.0);
    outColor = MeshOutput(StandardLighting(surface), emission, baseColor.a);
}
