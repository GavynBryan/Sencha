#pragma once

#include <render/RenderViewFrame.h>
#include <render/ShadowResidency.h>
#include <render/ShadowResidencyTypes.h>

#include <span>
#include <vector>

// Every view's shadow requests as the one ShadowResidency::Update a frame makes
// reads them: the first view's in its order, then each light only a later view
// asks for. A merged request's LightIndex is its own position, so a grant names
// the request it answers, and each view's lights take the grant by the light's
// key. docs/renderer/linked-views.md, "Shadows".
class ViewShadowRequests
{
public:
    void Merge(std::span<const RenderViewFrame> views);

    [[nodiscard]] std::span<const SpotShadowRequest> Spot() const { return SpotRequests; }
    [[nodiscard]] std::span<const PointShadowRequest> Point() const { return PointRequests; }

    // Stamps the grants of the update made from these requests onto `view`'s
    // lights, and copies the slot records every view samples.
    void ApplyGrants(const ShadowResidency& residency, RenderViewFrame& view) const;

private:
    std::vector<SpotShadowRequest> SpotRequests;
    std::vector<PointShadowRequest> PointRequests;
};
