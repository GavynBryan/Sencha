#pragma once

#include <render/RenderViewFrame.h>
#include <render/ShadowResidency.h>
#include <render/ShadowResidencyTypes.h>

#include <span>
#include <vector>

// Every view's shadow requests merged for the frame's one ShadowResidency::Update,
// each request's LightIndex its own position; views take grants by light key.
// docs/renderer/linked-views.md, "Shadows".
class ViewShadowRequests
{
public:
    void Merge(const RenderViewFrame& main, std::span<const RenderViewFrame> linked);

    [[nodiscard]] std::span<const SpotShadowRequest> Spot() const { return SpotRequests; }
    [[nodiscard]] std::span<const PointShadowRequest> Point() const { return PointRequests; }

    // Stamps the grants of the update made from these requests onto `view`'s
    // lights, and copies the slot records every view samples.
    void ApplyGrants(const ShadowResidency& residency, RenderViewFrame& view) const;

private:
    std::vector<SpotShadowRequest> SpotRequests;
    std::vector<PointShadowRequest> PointRequests;
};
