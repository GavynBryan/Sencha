#pragma once

#include <math/Mat.h>
#include <math/geometry/3d/ApertureFrame.h>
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
    // The camera's projection before any oblique near plane: what the view's
    // directions are read through, the sky's above all.
    Mat4 DirectionProjection = Mat4::Identity();
    RenderQueue Queue;
    // The view's lights, ambient and sky. Its tunables persist across frames.
    RenderLightSet Lights;
    ParticleRenderFrame Particles;
    std::vector<SpotShadowRequest> SpotShadowRequests;
    std::vector<PointShadowRequest> PointShadowRequests;
    LightExtractionCounts LightCounts;
    // Link apertures this view draws as the flat surface.
    std::vector<ApertureFrame> FlatApertures;
    // Whether the frame's linked views are shown on this view's apertures; the main view only.
    bool ShowsLinkedViews = false;
    // Surfaces drawn in this view are clamped to the nearest depth, not clipped by the near plane: a view
    // whose near plane is the camera's. A linked view's near plane is its exit plane.
    bool ClampsSurfaceDepth = false;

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
        FlatApertures.clear();
        ShowsLinkedViews = false;
        ClampsSurfaceDepth = false;
    }
};

inline constexpr std::size_t kMainRenderView = 0;
// The most linked views a frame draws; render.linked_views.max is clamped to it.
inline constexpr std::uint32_t kMaxLinkedViews = 4;
inline constexpr std::size_t kMaxRenderViews = 1 + kMaxLinkedViews;

// The frame's drawn-particle budgets: quads and ribbon joints, and mesh particles.
struct ParticleBudgets
{
    std::uint32_t Instances = 0;
    std::uint32_t MeshInstances = 0;
};

// What `budget` leaves once `earlier` views took theirs: the main view fills
// first, linked views take the rest in order.
[[nodiscard]] inline ParticleBudgets ParticleBudgetsLeft(ParticleBudgets budget, std::span<const RenderViewFrame> earlier)
{
    std::size_t instances = 0;
    std::size_t meshInstances = 0;
    for (const RenderViewFrame& view : earlier)
    {
        instances += view.Particles.Instances.size();
        meshInstances += view.Particles.MeshInstances.size();
    }
    const auto left = [](std::uint32_t total, std::size_t taken) {
        return total > taken ? static_cast<std::uint32_t>(total - taken) : 0u;
    };
    return ParticleBudgets{ left(budget.Instances, instances), left(budget.MeshInstances, meshInstances) };
}
