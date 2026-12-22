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

// Gives `setSlot` the LightIndex of each of `mine` that was granted a slot, and the slot.
template <typename Request, typename Grant, typename SetSlot>
void ForEachGranted(std::span<const Grant> grants, std::span<const Request> merged, std::span<const Request> mine,
                    SetSlot&& setSlot)
{
    for (const Grant& grant : grants)
    {
        if (grant.LightIndex >= merged.size())
            continue;
        const RenderEntityKey& key = merged[grant.LightIndex].Key;
        const auto found = std::ranges::find_if(mine, [&](const Request& request) { return request.Key == key; });
        if (found != mine.end())
            setSlot(found->LightIndex, grant.SlotIndex);
    }
}

[[nodiscard]] bool OutranksForShadow(const SpotShadowRequest& a, const SpotShadowRequest& b)
{
    return a.Score != b.Score ? a.Score > b.Score : a.Key < b.Key;
}
} // namespace

void ViewShadowRequests::Merge(const RenderViewFrame& main, std::span<const RenderViewFrame> linked,
                               std::uint32_t maxShadowedImages)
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
    MergeLightImages(main, linked, maxShadowedImages);
}

void ViewShadowRequests::AddLightImages(std::span<const SpotShadowRequest> requests)
{
    for (const SpotShadowRequest& request : requests)
    {
        const auto held = std::ranges::find(ImageRequests, request.Key, &SpotShadowRequest::Key);
        if (held == ImageRequests.end())
            ImageRequests.push_back(request);
        else
            held->Score = std::max(held->Score, request.Score);
    }
}

void ViewShadowRequests::MergeLightImages(const RenderViewFrame& main, std::span<const RenderViewFrame> linked,
                                          std::uint32_t maxShadowed)
{
    ImageRequests.clear();
    AddLightImages(main.LightImageShadowRequests);
    for (const RenderViewFrame& view : linked)
        AddLightImages(view.LightImageShadowRequests);
    ImagesWanted = static_cast<std::uint32_t>(ImageRequests.size());

    for (SpotShadowRequest& request : ImageRequests)
        if (std::ranges::find(ImagesAskedLastFrame, request.Key) != ImagesAskedLastFrame.end())
            request.Score *= ShadowResidency::kHolderScoreMultiplier;
    std::ranges::sort(ImageRequests, OutranksForShadow);
    if (ImageRequests.size() > maxShadowed)
        ImageRequests.resize(maxShadowed);
    for (std::size_t index = 0; index < ImageRequests.size(); ++index)
        ImageRequests[index].LightIndex = static_cast<std::uint32_t>(index);
}

LightImageShadowReport ViewShadowRequests::FinishFrame(const ShadowResidency& residency)
{
    LightImageShadowReport report{
        .Wanted = ImagesWanted,
        .Shadowed = static_cast<std::uint32_t>(residency.LightImageGrants().size()),
    };
    const RepeatedFailureLog::Report period = UnshadowedImages.EndPeriod(report.Unshadowed());
    report.Started = period.Started;
    report.Ended = period.Ended;

    ImagesAskedLastFrame.clear();
    for (const SpotShadowRequest& request : ImageRequests)
        ImagesAskedLastFrame.push_back(request.Key);
    ImageRequests.clear();
    ImagesWanted = 0;
    return report;
}

void ViewShadowRequests::ApplyGrants(const ShadowResidency& residency, RenderViewFrame& view) const
{
    const auto toLight = [&lights = view.Lights](std::uint32_t light, std::uint32_t slot) {
        if (light < lights.Count)
            lights.Lights[light].ShadowIndex = slot;
    };
    const auto toLightImage = [&lights = view.Lights](std::uint32_t image, std::uint32_t slot) {
        if (image < lights.LightImageCount)
            lights.LightImages[image].Light.ShadowIndex = slot;
    };
    using SpotRequestSpan = std::span<const SpotShadowRequest>;
    using PointRequestSpan = std::span<const PointShadowRequest>;
    ForEachGranted(residency.Grants(), SpotRequestSpan(SpotRequests), SpotRequestSpan(view.SpotShadowRequests),
                   toLight);
    ForEachGranted(residency.PointGrants(), PointRequestSpan(PointRequests),
                   PointRequestSpan(view.PointShadowRequests), toLight);
    ForEachGranted(residency.LightImageGrants(), SpotRequestSpan(ImageRequests),
                   SpotRequestSpan(view.LightImageShadowRequests), toLightImage);
    residency.CopySlotRecords(view.Lights);
}
