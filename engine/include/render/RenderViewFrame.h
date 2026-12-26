#pragma once

#include <math/Mat.h>
#include <math/geometry/3d/ApertureFrame.h>
#include <render/CameraProjection.h>
#include <render/RenderLight.h>
#include <render/RenderQueue.h>
#include <render/ShadowResidencyTypes.h>
#include <render/extract/Camera.h>
#include <render/extract/LightExtractionSystem.h>
#include <render/extract/ParticleExtraction.h>

#include <cstddef>
#include <cstdint>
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
    // Of the view's light images that want a shadow; LightIndex is the image's.
    std::vector<SpotShadowRequest> LightImageShadowRequests;
    LightExtractionCounts LightCounts;
    // Link apertures this view draws as the flat surface.
    std::vector<ApertureFrame> FlatApertures;
    // Surfaces drawn in this view are clamped to the nearest depth, not clipped by the near plane: a view
    // whose near plane is the camera's. A linked view's near plane is its exit plane.
    bool ClampsSurfaceDepth = false;
    // Whether surfaces that bend or mirror the scene on screen get a copy of it: a tunable, which persists.
    bool CopiesSceneColor = true;
    // Whether blended surfaces that mirror the room look for it on screen first, which needs that copy too. For the
    // presentation's own view only, and a tunable, which persists.
    bool MirrorsSceneOnScreen = false;
    // The same for polished opaque surfaces.
    bool PolishedMirrorsSceneOnScreen = false;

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
        LightImageShadowRequests.clear();
        LightCounts = {};
        FlatApertures.clear();
        ClampsSurfaceDepth = false;
    }

    // Whether what a surface mirrors can be looked for on screen: in the copy, along a ray that vanishes somewhere.
    [[nodiscard]] bool ScreenCanBeSearched() const { return CopiesSceneColor && HasPerspective(Camera.Projection); }
};

inline constexpr std::size_t kMainRenderView = 0;
// The most linked views a frame draws at every depth together; render.linked_views.max
// is clamped to it. docs/renderer/constraints.md, "Linked views".
inline constexpr std::uint32_t kMaxLinkedViews = 8;
inline constexpr std::size_t kMaxRenderViews = 1 + kMaxLinkedViews;

// The frame's drawn-particle budgets: quads and ribbon joints, and mesh particles.
struct ParticleBudgets
{
    std::uint32_t Instances = 0;
    std::uint32_t MeshInstances = 0;
};

// What `budget` leaves once `view` took its share.
[[nodiscard]] inline ParticleBudgets ParticleBudgetsLeft(ParticleBudgets budget, const RenderViewFrame& view)
{
    const auto left = [](std::uint32_t total, std::size_t taken) {
        return total > taken ? static_cast<std::uint32_t>(total - taken) : 0u;
    };
    return ParticleBudgets{ left(budget.Instances, view.Particles.Instances.size()),
                            left(budget.MeshInstances, view.Particles.MeshInstances.size()) };
}
