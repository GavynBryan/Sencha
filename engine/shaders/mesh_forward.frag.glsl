#version 450
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require

#include "mesh_view.glsli"
#include "shadow_sampling.glsli"
#include "probe_sampling.glsli"
#include "mesh_material.glsli"
#include "lighting.glsli"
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
    vec3 geometricNormal = normalize(inWorldNormal);
    vec3 normal = ResolveWorldNormal(geometricNormal);
    vec3 viewDirection = normalize(frame.ViewPositionTime.xyz - inWorldPos);

    float hemi = 0.5 + 0.5 * normal.y;
    vec3 ambientColor = mix(frame.AmbientGround.rgb, frame.AmbientSky.rgb, hemi);
    ambientColor = SampleProbeAmbient(inWorldPos, normal, ambientColor);
    ambientColor = max(ambientColor, vec3(max(frame.MinAmbient, 0.0)));
    // Baked AO joins the material's own occlusion channel on the ambient
    // term only; direct light, baked direct, and emission stay untouched.
    vec3 lit = baseColor.rgb * ambientColor * clamp(orm.r, 0.0, 1.0)
        * SampleBakedAo();

    float roughness = clamp(pushData.RoughnessFactor * orm.g, 0.0, 1.0);
    float metallic = clamp(pushData.MetallicFactor * orm.b, 0.0, 1.0);
    float specularExponent = exp2(mix(11.0, 1.0, roughness));
    vec3 specularTint = mix(vec3(1.0), baseColor.rgb, metallic);
    float diffuseWrap = max(frame.DiffuseWrap, 0.0);

    bool chartedReceiver = pushData.LightmapTextureIndex != 0xFFFFFFFFu;
    uint count = min(frame.LightCount, MAX_LIGHTS);
    for (uint i = 0u; i < count; ++i)
    {
        GpuLight light = frame.Lights[i];
        CONTINUE_UNLESS_LIGHT_LIVE(light, chartedReceiver);
        CONTINUE_UNLESS_LIGHT_IN_RANGE(light, inWorldPos)

        float shadowVisibility = ResolveFilteredShadowVisibility(
            light, inWorldPos, geometricNormal);
        DirectLightTerms terms = EvaluateDirectLight(
            light, inWorldPos, normal, viewDirection, diffuseWrap,
            specularExponent, shadowVisibility);

        lit += baseColor.rgb * terms.Diffuse * terms.Radiance;
        lit += specularTint * terms.Specular * terms.Radiance;
    }

#ifdef MESH_LIGHT_IMAGES
    uint imageCount = min(frame.LightImageCount, MAX_LIGHT_IMAGES);
    for (uint i = 0u; i < imageCount; ++i)
    {
        GpuLightImage image = frame.LightImages[i];
        CONTINUE_UNLESS_LIGHT_LIVE(image.Light, chartedReceiver);
        CONTINUE_UNLESS_LIGHT_IN_RANGE(image.Light, inWorldPos)
        if (!LightImageReaches(image, inWorldPos))
            continue;

        float shadowVisibility = ResolveLightImageShadowVisibility(image, inWorldPos, geometricNormal);
        DirectLightTerms terms = EvaluateDirectLight(
            image.Light, inWorldPos, normal, viewDirection, diffuseWrap,
            specularExponent, shadowVisibility);
        lit += baseColor.rgb * terms.Diffuse * terms.Radiance;
        lit += specularTint * terms.Specular * terms.Radiance;
    }
#endif

    // Baked static direct diffuse (diffuse only, no specular). The lights
    // that fed this term are skipped by the loop above on charted receivers,
    // so it does not double-count. Zero on unbaked meshes.
    if (frame.BakedDirectEnabled != 0u)
        lit += baseColor.rgb * SampleBakedDirect();

    outColor = MeshOutput(lit, emission, baseColor.a);
}
