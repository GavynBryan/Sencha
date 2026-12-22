#include <render/ShadowResidency.h>
#include <render/ViewShadowRequests.h>

#include <gtest/gtest.h>

#include <array>
#include <span>
#include <utility>
#include <vector>

namespace
{
RenderEntityKey KeyOf(std::uint32_t light)
{
    return RenderEntityKey{ .Entity = EntityId{ light, 1 } };
}

SpotShadowRequest Spot(std::uint32_t light, std::uint32_t lightIndex, float score)
{
    return SpotShadowRequest{
        .Key = KeyOf(light),
        .LightIndex = lightIndex,
        .Score = score,
        .TileSize = 512,
        .Policy = ShadowUpdatePolicy::EveryFrame,
        .StateHash = light,
        .SamplingParams = Vec4(0.01f, 1.5f, 1.0f, 0.0f),
        .Bounds = Sphere(Vec3d(10.0f * static_cast<float>(light), 0.0f, 0.0f), 4.0f),
    };
}

PointShadowRequest Point(std::uint32_t light, std::uint32_t lightIndex, float score)
{
    const float x = 10.0f * static_cast<float>(light);
    return PointShadowRequest{
        .Key = KeyOf(light),
        .LightIndex = lightIndex,
        .Score = score,
        .Policy = ShadowUpdatePolicy::EveryFrame,
        .StateHash = light,
        .View = PointShadowView{ .PositionFar = Vec4(x, 0.0f, 0.0f, 20.0f), .Params = Vec4(0.4f, 1.5f, 1.0f, 0.0f) },
        .Bounds = Sphere(Vec3d(x, 0.0f, 0.0f), 20.0f),
    };
}

// A view's light set with `count` lights, none shadowed yet.
void Lights(RenderViewFrame& view, std::uint32_t count)
{
    view.Lights.Reset();
    for (std::uint32_t light = 0; light < count; ++light)
        (void)view.Lights.Add(GpuLight{});
}

constexpr std::uint32_t kNoShadowedImages = 0;
const ShadowResidencyBudgets kTwoSpotSlots{ .MaxSlots = 2, .MaxPointSlots = 1, .MaxViewsPerFrame = 0 };
} // namespace

// The one-view frame is the frame the runtime drew before linked views: merging
// and granting by key must give exactly what the direct update and ApplyGrants gave.
TEST(ViewShadowRequests, OneViewIsGrantedExactlyAsTheDirectUpdate)
{
    RenderViewFrame direct;
    Lights(direct, 5);
    direct.SpotShadowRequests = { Spot(11, 0, 3.0f), Spot(12, 2, 9.0f), Spot(13, 4, 1.0f) };
    direct.PointShadowRequests = { Point(21, 1, 2.0f), Point(22, 3, 5.0f) };
    RenderViewFrame merged = direct;

    ShadowResidency directResidency;
    ShadowResidency mergedResidency;
    ViewShadowRequests requests;
    for (int frame = 0; frame < 3; ++frame)
    {
        directResidency.Update(direct.SpotShadowRequests, direct.PointShadowRequests, {}, kTwoSpotSlots);
        directResidency.ApplyGrants(direct.Lights);

        requests.Merge(merged, {}, kNoShadowedImages);
        mergedResidency.Update(requests.Spot(), requests.Point(), {}, kTwoSpotSlots);
        requests.ApplyGrants(mergedResidency, merged);

        for (std::uint32_t light = 0; light < direct.Lights.Count; ++light)
            EXPECT_EQ(merged.Lights.Lights[light].ShadowIndex, direct.Lights.Lights[light].ShadowIndex)
                << "light " << light << " frame " << frame;
        ASSERT_EQ(merged.Lights.SpotShadowCount, direct.Lights.SpotShadowCount);
        ASSERT_EQ(merged.Lights.PointShadowCount, direct.Lights.PointShadowCount);
        for (std::uint32_t slot = 0; slot < direct.Lights.SpotShadowCount; ++slot)
            EXPECT_EQ(merged.Lights.SpotShadows[slot].AtlasScaleBias, direct.Lights.SpotShadows[slot].AtlasScaleBias);
        EXPECT_EQ(mergedResidency.FrameStats().Spot.DeniedRequests, directResidency.FrameStats().Spot.DeniedRequests);
    }
}

TEST(ViewShadowRequests, ALightTwoViewsSeeIsRequestedOnceAndShadowsBoth)
{
    std::array<RenderViewFrame, 2> views;
    Lights(views[0], 2);
    Lights(views[1], 3);
    views[0].SpotShadowRequests = { Spot(11, 1, 4.0f) };
    // The linked view packs the same light at another index, and one of its own.
    views[1].SpotShadowRequests = { Spot(14, 0, 8.0f), Spot(11, 2, 1.0f) };

    ViewShadowRequests requests;
    requests.Merge(views[0], std::span<const RenderViewFrame>(views).subspan(1), kNoShadowedImages);
    ASSERT_EQ(requests.Spot().size(), 2u);
    EXPECT_EQ(requests.Spot()[0].Key, KeyOf(11));
    EXPECT_FLOAT_EQ(requests.Spot()[0].Score, 4.0f) << "the main view's request is the one kept";
    EXPECT_EQ(requests.Spot()[1].Key, KeyOf(14));
    EXPECT_EQ(requests.Spot()[1].LightIndex, 1u);

    ShadowResidency residency;
    residency.Update(requests.Spot(), requests.Point(), {}, kTwoSpotSlots);
    requests.ApplyGrants(residency, views[0]);
    requests.ApplyGrants(residency, views[1]);

    const std::uint32_t shared = views[0].Lights.Lights[1].ShadowIndex;
    EXPECT_NE(shared, UINT32_MAX);
    EXPECT_EQ(views[1].Lights.Lights[2].ShadowIndex, shared);
    EXPECT_NE(views[1].Lights.Lights[0].ShadowIndex, UINT32_MAX);
    EXPECT_NE(views[1].Lights.Lights[0].ShadowIndex, shared);
    EXPECT_EQ(views[0].Lights.Lights[0].ShadowIndex, UINT32_MAX);
    EXPECT_EQ(views[0].Lights.SpotShadowCount, views[1].Lights.SpotShadowCount);
}

TEST(ViewShadowRequests, ALinkedViewsLightPastTheBudgetIsDeniedAndCounted)
{
    std::array<RenderViewFrame, 2> views;
    Lights(views[0], 2);
    Lights(views[1], 1);
    views[0].SpotShadowRequests = { Spot(11, 0, 4.0f), Spot(12, 1, 3.0f) };
    views[1].SpotShadowRequests = { Spot(15, 0, 1.0f) };

    ViewShadowRequests requests;
    requests.Merge(views[0], std::span<const RenderViewFrame>(views).subspan(1), kNoShadowedImages);
    ShadowResidency residency;
    residency.Update(requests.Spot(), requests.Point(), {}, kTwoSpotSlots);
    requests.ApplyGrants(residency, views[1]);
    EXPECT_EQ(views[1].Lights.Lights[0].ShadowIndex, UINT32_MAX);
    EXPECT_EQ(residency.FrameStats().Spot.DeniedRequests, 1u);
}

namespace
{
// A view that drew one light image for each of `requests`, in their order.
void LightImages(RenderViewFrame& view, std::vector<SpotShadowRequest> requests)
{
    view.Lights.Reset();
    view.Lights.LightImageCount = static_cast<std::uint32_t>(requests.size());
    for (std::uint32_t image = 0; image < view.Lights.LightImageCount; ++image)
    {
        view.Lights.LightImages[image] = {};
        requests[image].LightIndex = image;
    }
    view.LightImageShadowRequests = std::move(requests);
}

std::vector<std::uint32_t> LightsOf(std::span<const SpotShadowRequest> requests)
{
    std::vector<std::uint32_t> lights;
    for (const SpotShadowRequest& request : requests)
        lights.push_back(request.Key.Entity.Index);
    return lights;
}

const ShadowResidencyBudgets kNoViewLimit{ .MaxViewsPerFrame = 0 };
} // namespace

TEST(LightImageShadowRequests, AnImageTwoViewsDrawIsAskedForOnceAtItsBestAndShadowsBoth)
{
    std::array<RenderViewFrame, 2> views;
    LightImages(views[0], { Spot(1, 0, 2.0f), Spot(2, 0, 3.0f) });
    LightImages(views[1], { Spot(3, 0, 1.0f), Spot(1, 0, 9.0f) });
    const std::span<const RenderViewFrame> linked = std::span<const RenderViewFrame>(views).subspan(1);

    ViewShadowRequests requests;
    requests.Merge(views[0], linked, 2);
    EXPECT_EQ(LightsOf(requests.LightImages()), (std::vector<std::uint32_t>{ 1, 2 }));
    ShadowResidency residency;
    residency.Update(requests.Spot(), requests.Point(), {}, kNoViewLimit, requests.LightImages());
    requests.ApplyGrants(residency, views[0]);
    requests.ApplyGrants(residency, views[1]);

    const auto slotOf = [](const RenderViewFrame& view, std::uint32_t image) {
        return view.Lights.LightImages[image].Light.ShadowIndex;
    };
    EXPECT_NE(slotOf(views[0], 0), UINT32_MAX);
    EXPECT_EQ(slotOf(views[1], 1), slotOf(views[0], 0));
    EXPECT_NE(slotOf(views[0], 1), UINT32_MAX);
    EXPECT_NE(slotOf(views[0], 1), slotOf(views[0], 0));
    EXPECT_EQ(slotOf(views[1], 0), UINT32_MAX) << "past the cap it is drawn unshadowed";
    EXPECT_EQ(views[1].Lights.SpotShadowCount, 2u);

    const LightImageShadowReport report = requests.FinishFrame(residency);
    EXPECT_EQ(report.Wanted, 3u);
    EXPECT_EQ(report.Shadowed, 2u);
    EXPECT_EQ(report.Unshadowed(), 1u);
}

TEST(LightImageShadowRequests, TheCapKeepsTheSameImagesWhateverTheirOrderAndFavoursThoseItKept)
{
    RenderViewFrame view;
    ShadowResidency residency;
    ViewShadowRequests requests;
    const auto kept = [&](std::vector<SpotShadowRequest> images) {
        LightImages(view, std::move(images));
        requests.Merge(view, {}, 2);
        const std::vector<std::uint32_t> lights = LightsOf(requests.LightImages());
        (void)requests.FinishFrame(residency);
        return lights;
    };
    const std::vector<std::uint32_t> lowest{ 1, 2 };
    EXPECT_EQ(kept({ Spot(3, 0, 1.0f), Spot(2, 0, 1.0f), Spot(1, 0, 1.0f) }), lowest);
    EXPECT_EQ(kept({ Spot(1, 0, 1.0f), Spot(3, 0, 1.2f), Spot(2, 0, 1.0f) }), lowest) << "a little brighter";
    EXPECT_EQ(kept({ Spot(1, 0, 1.0f), Spot(3, 0, 1.3f), Spot(2, 0, 1.0f) }), (std::vector<std::uint32_t>{ 3, 1 }));
}

TEST(LightImageShadowRequests, ImagesWithoutTheirShadowAreReportedOnceAtEachEnd)
{
    RenderViewFrame view;
    ShadowResidency residency;
    ViewShadowRequests requests;
    const auto frame = [&](std::uint32_t images) {
        std::vector<SpotShadowRequest> wanted;
        for (std::uint32_t light = 1; light <= images; ++light)
            wanted.push_back(Spot(light, 0, 1.0f));
        LightImages(view, std::move(wanted));
        requests.Merge(view, {}, 1);
        residency.Update(requests.Spot(), requests.Point(), {}, kNoViewLimit, requests.LightImages());
        return requests.FinishFrame(residency);
    };
    EXPECT_FALSE(frame(1).Started);
    EXPECT_TRUE(frame(3).Started);
    const LightImageShadowReport second = frame(3);
    EXPECT_FALSE(second.Started);
    EXPECT_FALSE(second.Ended.has_value());
    EXPECT_EQ(second.Unshadowed(), 2u);

    // The frame that ends it merged nothing: no link carries light any more.
    residency.Update({}, {}, {}, kNoViewLimit);
    const LightImageShadowReport quiet = requests.FinishFrame(residency);
    EXPECT_EQ(quiet.Wanted, 0u);
    ASSERT_TRUE(quiet.Ended.has_value());
    EXPECT_EQ(quiet.Ended->Periods, 2u);
    EXPECT_EQ(quiet.Ended->Failures, 4u);
    EXPECT_FALSE(requests.FinishFrame(residency).Ended.has_value());
}
