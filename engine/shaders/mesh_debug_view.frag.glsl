#version 450
#extension GL_GOOGLE_include_directive : require

#define SENCHA_DEBUG_VIEWS 1
#include "mesh_view.glsli"
#include "shadow_sampling.glsli"
#include "mesh_material.glsli"
#include "lighting.glsli"
#include "mesh_clip_fragment.glsli"
#include "reflection_sampling.glsli"

layout(location = 0) out vec4 outColor;

const uint DEBUG_WORLD_NORMALS = 1u;
const uint DEBUG_NORMAL_MAP = 2u;
const uint DEBUG_NORMAL_DELTA = 3u;
const uint DEBUG_DIFFUSE = 4u;
const uint DEBUG_SPECULAR = 5u;
const uint DEBUG_EMISSION = 6u;
const uint DEBUG_ROUGHNESS = 7u;
const uint DEBUG_LIGHT_COMPLEXITY = 8u;
const uint DEBUG_SHADOW_FILTERED = 9u;
const uint DEBUG_SHADOW_RAW = 10u;
const uint DEBUG_OVERDRAW = 11u;
const uint DEBUG_BAKED_DIRECT = 12u;
const uint DEBUG_LIGHTMAP_TEXELS = 13u;
const uint DEBUG_BAKED_AO = 14u;
const uint DEBUG_REFLECTIONS = 15u;
const uint DEBUG_REFLECTION_BLUR = 16u;

vec3 HeatColor(float value)
{
    float t = clamp(value, 0.0, 1.0);
    return clamp(vec3(1.5 * t, 1.5 - abs(3.0 * t - 1.5), 1.5 * (1.0 - t)),
                 0.0, 1.0);
}

// The room's picture laid back over the room: it lines up with the walls, and what moves is missing from it.
// Blurred as for one roughness at the volume's low x side and another at its high one. Black with no picture.
vec3 RoomPictureHere(float roughnessAtLowX, float roughnessAtHighX)
{
    for (uint index = 0u; index < frame.ReflectionVolumeCount; ++index)
    {
        GpuReflectionVolume volume = frame.ReflectionVolumes[index];
        if (!HoldsPoint(volume, inWorldPos))
            continue;
        float across = (inWorldPos.x - volume.BoxMinSlot.x) / (volume.BoxMaxWeight.x - volume.BoxMinSlot.x);
        return SampleReflectionToward(volume, inWorldPos, mix(roughnessAtLowX, roughnessAtHighX, across));
    }
    return vec3(0.0);
}

void main()
{
    DiscardBehindClipPlane();
    DiscardInsideOpenings();
    vec4 baseColor = SampleBaseColor();
    if (MATERIAL_ALPHA_MASK && baseColor.a < pushData.AlphaCutoff)
        discard;
    vec3 orm = SampleOrm();
    vec3 geometricNormal = normalize(inWorldNormal);
    vec3 normal = ResolveWorldNormal(geometricNormal);

    if (frame.DebugView == DEBUG_WORLD_NORMALS)
    {
        outColor = vec4(normal * 0.5 + 0.5, 1.0);
        return;
    }
    if (frame.DebugView == DEBUG_NORMAL_MAP)
    {
        outColor = vec4(SampleTangentNormal() * 0.5 + 0.5, 1.0);
        return;
    }
    if (frame.DebugView == DEBUG_NORMAL_DELTA)
    {
        float delta = acos(clamp(dot(geometricNormal, normal), -1.0, 1.0))
                    * (2.0 / 3.14159265);
        outColor = vec4(HeatColor(delta), 1.0);
        return;
    }
    if (frame.DebugView == DEBUG_EMISSION)
    {
        outColor = vec4(ResolveEmission(), 1.0);
        return;
    }
    if (frame.DebugView == DEBUG_ROUGHNESS)
    {
        float roughness = clamp(pushData.RoughnessFactor * orm.g, 0.0, 1.0);
        float exponent = SpecularExponent(roughness);
        outColor = vec4(roughness, log2(exponent) / log2(SpecularExponent(0.0)), 1.0 - roughness, 1.0);
        return;
    }
    if (frame.DebugView == DEBUG_OVERDRAW)
    {
        outColor = vec4(0.045, 0.012, 0.003, 1.0);
        return;
    }
    if (frame.DebugView == DEBUG_BAKED_DIRECT)
    {
        // The baked-static-direct lightmap term in isolation (raw irradiance,
        // before base color). Dynamic-lit and unbaked surfaces read black.
        outColor = vec4(SampleBakedDirect(), 1.0);
        return;
    }
    if (frame.DebugView == DEBUG_LIGHTMAP_TEXELS)
    {
        // Atlas texel checker tinted by the final UV: shows chart layout,
        // packing, gutters, and per-instance rects at a glance.
        if (pushData.LightmapTextureIndex == 0xFFFFFFFFu)
        {
            outColor = vec4(0.0, 0.0, 0.0, 1.0);
            return;
        }
        vec2 texel = inLightmapUv
            * vec2(textureSize(BindlessTextures[pushData.LightmapTextureIndex], 0));
        float checker = mod(floor(texel.x) + floor(texel.y), 2.0);
        outColor = vec4(mix(0.25, 1.0, checker) * vec3(inLightmapUv, 1.0), 1.0);
        return;
    }
    if (frame.DebugView == DEBUG_BAKED_AO)
    {
        // The baked ambient-occlusion factor as grayscale (1 = open, ignores
        // the render.ao.enabled toggle so the plane can be inspected while
        // its lighting effect is off). Surfaces without a plane read white.
        float ao = pushData.AoTextureIndex == 0xFFFFFFFFu
            ? 1.0
            : texture(BindlessTextures[pushData.AoTextureIndex], inLightmapUv).r;
        outColor = vec4(vec3(ao), 1.0);
        return;
    }

    if (frame.DebugView == DEBUG_REFLECTIONS)
    {
        outColor = vec4(RoomPictureHere(0.0, 0.0), 1.0);
        return;
    }
    if (frame.DebugView == DEBUG_REFLECTION_BLUR)
    {
        outColor = vec4(RoomPictureHere(0.0, 1.0), 1.0);
        return;
    }

    vec3 viewDirection = normalize(frame.ViewPositionTime.xyz - inWorldPos);
    float roughness = clamp(pushData.RoughnessFactor * orm.g, 0.0, 1.0);
    float metallic = clamp(pushData.MetallicFactor * orm.b, 0.0, 1.0);
    float specularExponent = SpecularExponent(roughness);
    vec3 specularTint = mix(vec3(1.0), baseColor.rgb, metallic);
    float diffuseWrap = max(frame.DiffuseWrap, 0.0);

    vec3 diffuseOnly = vec3(0.0);
    vec3 specularOnly = vec3(0.0);
    uint affectingLights = 0u;
    float filteredShadow = 1.0;
    float rawShadow = 1.0;
    bool hasShadow = false;

    bool chartedReceiver = pushData.LightmapTextureIndex != 0xFFFFFFFFu;
    uint count = min(frame.LightCount, MAX_LIGHTS);
    for (uint i = 0u; i < count; ++i)
    {
        GpuLight light = frame.Lights[i];
        CONTINUE_UNLESS_LIGHT_LIVE(light, chartedReceiver);

        float filtered = ResolveFilteredShadowVisibility(
            light, inWorldPos, geometricNormal);
        DirectLightTerms terms = EvaluateDirectLight(
            light, inWorldPos, normal, viewDirection, diffuseWrap,
            specularExponent, filtered);
        if (terms.Attenuation > 1e-5)
            ++affectingLights;

        diffuseOnly += baseColor.rgb * terms.Diffuse * terms.Radiance;
        specularOnly += specularTint * terms.Specular * terms.Radiance;

        bool validShadow = light.Type == 0u
            ? light.ShadowIndex < frame.PointShadowCount
            : light.ShadowIndex < frame.SpotShadowCount;
        if (pushData.ReceiveShadows != 0u
            && validShadow && terms.Attenuation > 1e-5)
        {
            hasShadow = true;
            filteredShadow = min(filteredShadow, filtered);
            float raw = light.Type == 0u
                ? SamplePointShadowRaw(light.ShadowIndex, inWorldPos, geometricNormal)
                : SampleSpotShadowRaw(light.ShadowIndex, inWorldPos, geometricNormal);
            rawShadow = min(rawShadow, mix(
                1.0, raw, clamp(frame.ShadowDarkness, 0.0, 1.0)));
        }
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
        if (terms.Attenuation > 1e-5)
            ++affectingLights;
        diffuseOnly += baseColor.rgb * terms.Diffuse * terms.Radiance;
        specularOnly += specularTint * terms.Specular * terms.Radiance;

        if (pushData.ReceiveShadows != 0u
            && image.Light.ShadowIndex < frame.SpotShadowCount && terms.Attenuation > 1e-5)
        {
            hasShadow = true;
            filteredShadow = min(filteredShadow, shadowVisibility);
            float raw = SampleSpotShadowRaw(image.Light.ShadowIndex, inWorldPos,
                LightImageNormalInTexels(image, inWorldPos, geometricNormal));
            rawShadow = min(rawShadow, mix(1.0, raw, clamp(frame.ShadowDarkness, 0.0, 1.0)));
        }
    }
#endif

    if (frame.DebugView == DEBUG_DIFFUSE)
        outColor = vec4(diffuseOnly, 1.0);
    else if (frame.DebugView == DEBUG_SPECULAR)
        outColor = vec4(specularOnly, 1.0);
    else if (frame.DebugView == DEBUG_LIGHT_COMPLEXITY)
        outColor = vec4(HeatColor(float(affectingLights) / 8.0), 1.0);
    else if (frame.DebugView == DEBUG_SHADOW_FILTERED)
        outColor = vec4(vec3(hasShadow ? filteredShadow : 1.0), 1.0);
    else if (frame.DebugView == DEBUG_SHADOW_RAW)
        outColor = vec4(vec3(hasShadow ? rawShadow : 1.0), 1.0);
    else
        outColor = vec4(1.0, 0.0, 1.0, 1.0);
}
