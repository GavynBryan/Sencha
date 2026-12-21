#pragma once

#include <core/logging/RepeatedFailureLog.h>
#include <render/RenderEntityKey.h>
#include <render/RenderViewFrame.h>
#include <render/ShadowResidency.h>
#include <render/ShadowResidencyTypes.h>

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

// The frame's shadowed light images: docs/renderer/linked-lights.md, "Limits".
struct LightImageShadowReport
{
    // Distinct images some view drew whose light casts live shadows.
    std::uint32_t Wanted = 0;
    std::uint32_t Shadowed = 0;
    // The frame opens a run of frames that drew some unshadowed.
    bool Started = false;
    std::optional<RepeatedFailureLog::Episode> Ended = std::nullopt;

    [[nodiscard]] std::uint32_t Unshadowed() const { return Wanted - Shadowed; }
};

// Every view's shadow requests merged for the frame's one ShadowResidency::Update,
// each request's LightIndex its own position; views take grants by light key.
// docs/renderer/linked-views.md, "Shadows".
class ViewShadowRequests
{
public:
    // Of the light images only the best `maxShadowedImages` are asked for.
    void Merge(const RenderViewFrame& main, std::span<const RenderViewFrame> linked, std::uint32_t maxShadowedImages);

    [[nodiscard]] std::span<const SpotShadowRequest> Spot() const { return SpotRequests; }
    [[nodiscard]] std::span<const PointShadowRequest> Point() const { return PointRequests; }
    [[nodiscard]] std::span<const SpotShadowRequest> LightImages() const { return ImageRequests; }

    // Stamps the grants of the update made from these requests onto `view`'s
    // lights, and copies the slot records every view samples.
    void ApplyGrants(const ShadowResidency& residency, RenderViewFrame& view) const;

    // Once a frame, after the update, merged or not, and after ApplyGrants for every view: it forgets the
    // requests that ApplyGrants reads.
    [[nodiscard]] LightImageShadowReport FinishFrame(const ShadowResidency& residency);

private:
    void MergeLightImages(const RenderViewFrame& main, std::span<const RenderViewFrame> linked,
                          std::uint32_t maxShadowed);
    void AddLightImages(std::span<const SpotShadowRequest> requests);

    std::vector<SpotShadowRequest> SpotRequests;
    std::vector<PointShadowRequest> PointRequests;
    std::vector<SpotShadowRequest> ImageRequests;
    // The images asked for last frame, which an image ranked a little above cannot displace.
    std::vector<RenderEntityKey> ImagesAskedLastFrame;
    std::uint32_t ImagesWanted = 0;
    RepeatedFailureLog UnshadowedImages;
};
