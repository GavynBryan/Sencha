#pragma once

#include <render/RenderLight.h>
#include <render/RenderQueue.h>
#include <render/ShadowResidencyTypes.h>
#include <render/extract/Camera.h>
#include <render/extract/LightExtractionSystem.h>
#include <render/extract/ParticleExtraction.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

// One view's share of the frame: the camera it is drawn from and what extraction
// found for that camera. The features that draw a view read only its record.
// docs/renderer/frame.md, "Views".
struct RenderViewFrame
{
    CameraRenderData Camera;
    RenderQueue Queue;
    // The view's lights, ambient and sky. Its tunables persist across frames.
    RenderLightSet Lights;
    ParticleRenderFrame Particles;
    std::vector<SpotShadowRequest> SpotShadowRequests;
    std::vector<PointShadowRequest> PointShadowRequests;
    LightExtractionCounts LightCounts;

    // Empties what extraction fills, keeping storage and tunables. The sky is
    // switched off, so a view nothing extracts draws no background through a
    // stale camera.
    void Reset()
    {
        Queue.Reset();
        Lights.Reset();
        Lights.SkyEnabled = false;
        Particles.Clear();
        SpotShadowRequests.clear();
        PointShadowRequests.clear();
        LightCounts = {};
    }
};

inline constexpr std::size_t kMainRenderView = 0;
// The most linked views a frame draws; render.linked_views.max is clamped to it.
inline constexpr std::uint32_t kMaxLinkedViews = 4;
inline constexpr std::size_t kMaxRenderViews = 1 + kMaxLinkedViews;

// What the frame's drawn-particle budget leaves once `earlier` views took
// theirs: the main view fills first, linked views take the rest in order.
[[nodiscard]] inline std::uint32_t ParticleBudgetLeft(std::uint32_t budget, std::span<const RenderViewFrame> earlier)
{
    std::size_t taken = 0;
    for (const RenderViewFrame& view : earlier)
        taken += view.Particles.Instances.size();
    return budget > taken ? static_cast<std::uint32_t>(budget - taken) : 0u;
}

[[nodiscard]] inline std::uint32_t MeshParticleBudgetLeft(std::uint32_t budget,
                                                          std::span<const RenderViewFrame> earlier)
{
    std::size_t taken = 0;
    for (const RenderViewFrame& view : earlier)
        taken += view.Particles.MeshInstances.size();
    return budget > taken ? static_cast<std::uint32_t>(budget - taken) : 0u;
}
