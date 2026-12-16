#include <render/ViewShadowRequests.h>

#include <algorithm>

namespace
{
template <typename Request>
void Append(std::vector<Request>& merged, std::span<const Request> requests, std::size_t earlierEnd)
{
    for (const Request& request : requests)
    {
        const auto earlier = std::span<const Request>(merged).first(earlierEnd);
        if (std::ranges::any_of(earlier, [&](const Request& held) { return held.Key == request.Key; }))
            continue;
        Request tagged = request;
        tagged.LightIndex = static_cast<std::uint32_t>(merged.size());
        merged.push_back(tagged);
    }
}

template <typename Request, typename Grant>
void Stamp(std::span<const Grant> grants, std::span<const Request> merged, std::span<const Request> mine,
           RenderLightSet& lights)
{
    for (const Grant& grant : grants)
    {
        if (grant.LightIndex >= merged.size())
            continue;
        const RenderEntityKey& key = merged[grant.LightIndex].Key;
        const auto found = std::ranges::find_if(mine, [&](const Request& request) { return request.Key == key; });
        if (found != mine.end() && found->LightIndex < lights.Count)
            lights.Lights[found->LightIndex].ShadowIndex = grant.SlotIndex;
    }
}
} // namespace

void ViewShadowRequests::Merge(const RenderViewFrame& main, std::span<const RenderViewFrame> linked)
{
    SpotRequests.clear();
    PointRequests.clear();
    const auto append = [this](const RenderViewFrame& view) {
        Append(SpotRequests, std::span<const SpotShadowRequest>(view.SpotShadowRequests), SpotRequests.size());
        Append(PointRequests, std::span<const PointShadowRequest>(view.PointShadowRequests), PointRequests.size());
    };
    append(main);
    for (const RenderViewFrame& view : linked)
        append(view);
}

void ViewShadowRequests::ApplyGrants(const ShadowResidency& residency, RenderViewFrame& view) const
{
    Stamp(residency.Grants(), std::span<const SpotShadowRequest>(SpotRequests),
          std::span<const SpotShadowRequest>(view.SpotShadowRequests), view.Lights);
    Stamp(residency.PointGrants(), std::span<const PointShadowRequest>(PointRequests),
          std::span<const PointShadowRequest>(view.PointShadowRequests), view.Lights);
    residency.CopySlotRecords(view.Lights);
}
