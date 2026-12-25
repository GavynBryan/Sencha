#pragma once

#include <render/LightGpuTypes.h>
#ifdef SENCHA_ENABLE_RENDER_PROFILING
#include <render/RenderDebugView.h>
#endif

// Frame-facing aggregate. GPU record definitions and packing mechanisms live
// in LightGpuTypes so descriptor/upload code can depend on payloads without
// inheriting this mutable frame state.
struct RenderLightSet
{
    Vec<3> AmbientSky = Vec<3>(0.10f, 0.12f, 0.15f);
    Vec<3> AmbientGround = Vec<3>(0.04f, 0.03f, 0.02f);

    float DiffuseWrap = 0.25f;
    float MinAmbient = 0.0f;
    float ShadowDarkness = 1.0f;
    float ShadowSoftness = 1.0f;
    float ShadowBiasConstant = 4.0f;
    float ShadowBiasSlope = 2.0f;
    bool BakedDirectEnabled = true;
    bool BakedAoEnabled = true;
    // Whether the background is drawn from the ambient hemisphere above rather
    // than left as the host's flat clear. Off restores the pre-gradient look in
    // both the game and the editor viewport.
    bool SkyEnabled = true;
#ifdef SENCHA_ENABLE_RENDER_PROFILING
    RenderDebugView DebugView = RenderDebugView::None;
#endif

    std::uint32_t Count = 0;
    GpuLight Lights[kMaxForwardLights];
    std::uint32_t SpotShadowCount = 0;
    SpotShadowView SpotShadows[kMaxSpotShadows];
    std::uint32_t PointShadowCount = 0;
    PointShadowView PointShadows[kMaxPointShadows];
    std::uint32_t ProbeVolumeCount = 0;
    // A point takes the first that covers it.
    GpuProbeVolume ProbeVolumes[kMaxActiveProbeVolumes];
    std::uint32_t ReflectionVolumeCount = 0;
    // Of several that hold a point the first counts.
    GpuReflectionVolume ReflectionVolumes[kMaxReflectionCubes];
    // True once a volume stands in the view, before it has a picture: the frame that first shows one should not
    // have to build them.
    bool NeedsReflectionPipelines = false;
    // Lights carried through links; they take no slot in Lights.
    std::uint32_t LightImageCount = 0;
    GpuLightImage LightImages[kMaxLightImages];
    // Main view only: the mesh pass builds the light image pipelines by it before any view draws an image.
    // True while an active link carries live light and render.light_images.max is above 0.
    bool LightImagesMayAppear = false;

    void Reset()
    {
        Count = 0;
        SpotShadowCount = 0;
        PointShadowCount = 0;
        ProbeVolumeCount = 0;
        ReflectionVolumeCount = 0;
        NeedsReflectionPipelines = false;
        LightImageCount = 0;
        LightImagesMayAppear = false;
    }

    bool AddProbeVolume(const GpuProbeVolume& volume)
    {
        if (ProbeVolumeCount >= kMaxActiveProbeVolumes)
            return false;
        ProbeVolumes[ProbeVolumeCount++] = volume;
        return true;
    }

    bool AddReflectionVolume(const GpuReflectionVolume& volume)
    {
        if (ReflectionVolumeCount >= kMaxReflectionCubes)
            return false;
        ReflectionVolumes[ReflectionVolumeCount++] = volume;
        NeedsReflectionPipelines = true;
        return true;
    }

    [[nodiscard]] std::uint32_t Add(const GpuLight& light)
    {
        if (Count >= kMaxForwardLights)
            return UINT32_MAX;
        Lights[Count] = light;
        return Count++;
    }

    void AddPoint(const Vec<3>& position, const PointLightComponent& light)
    {
        (void)Add(MakePointGpuLight(position, light));
    }

    void AddSpot(const Vec<3>& position, const Vec<3>& direction,
                 const SpotLightComponent& light)
    {
        (void)Add(MakeSpotGpuLight(position, direction, light));
    }
};

// A debug view shows the surfaces under the decals, except the one that counts what is drawn.
[[nodiscard]] inline bool DrawsDecals([[maybe_unused]] const RenderLightSet& lights)
{
#ifdef SENCHA_ENABLE_RENDER_PROFILING
    return lights.DebugView == RenderDebugView::None || lights.DebugView == RenderDebugView::Overdraw;
#else
    return true;
#endif
}

// A debug view's blended meshes write depth, so nothing may read the scene's while one is up.
[[nodiscard]] inline bool DrawsDebugView([[maybe_unused]] const RenderLightSet& lights)
{
#ifdef SENCHA_ENABLE_RENDER_PROFILING
    return lights.DebugView != RenderDebugView::None;
#else
    return false;
#endif
}
