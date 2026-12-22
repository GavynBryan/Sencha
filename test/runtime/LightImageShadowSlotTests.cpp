#include "LightImageTestScene.h"

#include <render/ShadowResidency.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <span>
#include <vector>

// How the shadow arbiter serves lights carried through links: after every other light, out of what they leave.
// docs/renderer/shadows.md, "Lights carried through links".
using namespace LightImageTestScene;

namespace
{
const ShadowResidencyBudgets kNoViewLimit{ .MaxViewsPerFrame = 0 };

SpotShadowRequest Ordinary(std::uint32_t light, ShadowUpdatePolicy policy = ShadowUpdatePolicy::OnChange,
                           std::uint32_t tileSize = 512, std::uint64_t stateHash = 1)
{
    return SpotShadowRequest{ .Key = { .Entity = EntityId{ light, 1 } },
                              .LightIndex = light,
                              .Score = 100.0f - static_cast<float>(light),
                              .TileSize = tileSize,
                              .Policy = policy,
                              .StateHash = stateHash,
                              .SamplingParams = Vec4(0.01f, 1.5f, 1.0f, 0.0f),
                              .Bounds = Sphere(Vec3d(1000.0f + static_cast<float>(light) * 10.0f, 0.0f, 0.0f), 4.0f) };
}

PointShadowRequest OrdinaryPoint(std::uint32_t light, std::uint64_t stateHash = 1)
{
    return PointShadowRequest{ .Key = { .Entity = EntityId{ light, 1 } },
                               .LightIndex = light,
                               .Score = 10.0f,
                               .StateHash = stateHash,
                               .View = { .PositionFar = Vec4(2000.0f, 0.0f, 0.0f, 20.0f), .Params = Vec4(0.4f, 1.5f, 1.0f, 0.0f) },
                               .Bounds = Sphere(Vec3d(2000.0f, 0.0f, 0.0f), 20.0f) };
}

// Its LightIndex is the light's number, as the one a view numbers its requests by would be.
SpotShadowRequest Carried(std::uint32_t light, ShadowUpdatePolicy policy = ShadowUpdatePolicy::OnChange,
                          const ApertureFrame& far = kHallEnd, std::uint32_t tileSize = 512)
{
    const auto image = CarryLightThroughLink(RenderEntityKey{ .Entity = EntityId{ light, 1 } },
                                             MakePointGpuLight(kInFrontOfRoomEnd, PointOf()), Way(kRoomEnd, far),
                                             LightShadowSettings{ .TileSize = tileSize, .Policy = policy });
    SpotShadowRequest request = *image->Shadow;
    request.LightIndex = light;
    return request;
}

std::vector<SpotShadowRequest> OrdinaryLights(std::uint32_t count, std::uint32_t tileSize = 512)
{
    std::vector<SpotShadowRequest> requests;
    for (std::uint32_t light = 0; light < count; ++light)
        requests.push_back(Ordinary(light, ShadowUpdatePolicy::OnChange, tileSize));
    return requests;
}

ShadowCasterEvent MovedAt(const Vec3d& centre)
{
    const Vec3d half{ 0.4f, 0.4f, 0.4f };
    return ShadowCasterEvent{ .Change = ShadowCasterEvent::Kind::Changed, .Bounds = Aabb3d(centre - half, centre + half) };
}
} // namespace

TEST(LightImageShadowSlots, AnImageTakesATileAndKeepsItWithoutDrawingAgain)
{
    ShadowResidency residency;
    const std::vector images{ Carried(1) };
    residency.Update({}, {}, {}, kNoViewLimit, images);
    ASSERT_EQ(residency.LightImageGrants().size(), 1u);
    const SpotShadowGrant granted = residency.LightImageGrants()[0];
    EXPECT_EQ(granted.LightIndex, 1u);
    ASSERT_EQ(residency.ScheduledViews().size(), 1u);
    EXPECT_TRUE(residency.ScheduledViews()[0].CarriedThrough.has_value());
    EXPECT_EQ(residency.FrameStats().LightImages.HeldRequests, 1u);
    EXPECT_EQ(residency.FrameStats().Spot.RequestCount, 0u);
    EXPECT_GT(residency.SlotHighWater(), granted.SlotIndex);
    const ShadowAtlasAllocation tile = residency.SlotInfo(granted.SlotIndex).Allocation;

    residency.Update({}, {}, {}, kNoViewLimit, images);
    ASSERT_EQ(residency.LightImageGrants().size(), 1u);
    EXPECT_EQ(residency.LightImageGrants()[0].SlotIndex, granted.SlotIndex);
    EXPECT_EQ(residency.SlotInfo(granted.SlotIndex).Allocation, tile);
    EXPECT_TRUE(residency.ScheduledViews().empty());
    EXPECT_EQ(residency.FrameStats().LightImages.CachedSlots, 1u);
}

// Five hundred frames of churn, run twice: carried lights change nothing an ordinary light gets.
TEST(LightImageShadowSlots, OrdinaryLightsGetExactlyWhatTheyWouldWithoutAnyImage)
{
    ShadowResidency with;
    ShadowResidency without;
    std::uint32_t imagesGranted = 0;
    std::uint32_t imagesDenied = 0;
    for (std::uint32_t frame = 1; frame <= 500; ++frame)
    {
        const ShadowResidencyBudgets budgets{ .MaxSlots = frame % 200 < 100 ? kMaxSpotShadows : 4u,
                                              .MaxViewsPerFrame = frame % 150 < 75 ? 3u : 0u };
        std::vector<SpotShadowRequest> spots;
        for (std::uint32_t light = 0; light < 7; ++light)
        {
            // Away five frames in thirty, so its slot is never old enough for an image to take.
            if ((frame / 5 + light) % 6 == 0)
                continue;
            spots.push_back(Ordinary(light, light % 3 == 2 ? ShadowUpdatePolicy::EveryFrame : ShadowUpdatePolicy::OnChange,
                                     light % 4 == 1 ? 1024u : 512u, 1 + frame / (7 + light)));
        }
        const std::vector points{ OrdinaryPoint(50, 1 + frame / 40) };
        const std::vector images{ Carried(1, ShadowUpdatePolicy::EveryFrame), Carried(2) };
        std::vector<ShadowCasterEvent> events;
        if (frame % 17 == 0)
            events = { MovedAt(Vec3d{ 1010.0f, 0.0f, 0.0f }), MovedAt(kInFrontOfHallEnd) };

        with.Update(spots, points, events, budgets, images);
        without.Update(spots, points, events, budgets);

        ASSERT_EQ(with.Grants().size(), without.Grants().size()) << frame;
        for (std::size_t grant = 0; grant < with.Grants().size(); ++grant)
        {
            const std::uint32_t slot = with.Grants()[grant].SlotIndex;
            ASSERT_EQ(with.Grants()[grant].LightIndex, without.Grants()[grant].LightIndex) << frame;
            ASSERT_EQ(slot, without.Grants()[grant].SlotIndex) << frame;
            ASSERT_EQ(with.SlotInfo(slot).Allocation, without.SlotInfo(slot).Allocation) << frame;
        }
        ASSERT_EQ(with.PointGrants().size(), without.PointGrants().size()) << frame;
        ASSERT_EQ(with.ScheduledPointFaces().size(), without.ScheduledPointFaces().size()) << frame;
        ASSERT_GE(with.ScheduledViews().size(), without.ScheduledViews().size()) << frame;
        for (std::size_t view = 0; view < without.ScheduledViews().size(); ++view)
            ASSERT_EQ(with.ScheduledViews()[view].SlotIndex, without.ScheduledViews()[view].SlotIndex) << frame;
        imagesGranted += static_cast<std::uint32_t>(with.LightImageGrants().size());
        imagesDenied += 2u - static_cast<std::uint32_t>(with.LightImageGrants().size());
    }
    EXPECT_GT(imagesGranted, 100u);
    EXPECT_GT(imagesDenied, 100u);
}

TEST(LightImageShadowSlots, ImagesGiveWayToOrdinaryLightsTheSameFrame)
{
    ShadowResidency residency;
    const std::vector images{ Carried(101), Carried(102) };
    residency.Update(OrdinaryLights(kMaxSpotShadows - 1), {}, {}, kNoViewLimit, images);
    EXPECT_EQ(residency.Grants().size(), kMaxSpotShadows - 1);
    ASSERT_EQ(residency.LightImageGrants().size(), 1u);
    EXPECT_EQ(residency.LightImageGrants()[0].LightIndex, 101u) << "the stronger image has the one slot left";
    EXPECT_EQ(residency.FrameStats().LightImages.DeniedRequests, 1u);

    residency.Update(OrdinaryLights(kMaxSpotShadows), {}, {}, kNoViewLimit, images);
    EXPECT_EQ(residency.Grants().size(), kMaxSpotShadows);
    EXPECT_TRUE(residency.LightImageGrants().empty());
    EXPECT_EQ(residency.LiveLightImageSlotCount(), 0u);
}

TEST(LightImageShadowSlots, AnAtlasOrdinaryLightsFillLeavesNoTileForAnImage)
{
    ShadowResidency residency;
    const std::vector images{ Carried(101) };
    residency.Update(OrdinaryLights(4, 1024), {}, {}, kNoViewLimit, images);
    EXPECT_EQ(residency.Grants().size(), 4u);
    EXPECT_TRUE(residency.LightImageGrants().empty());
    EXPECT_EQ(residency.ScheduledViews().size(), 4u);
}

TEST(LightImageShadowSlots, ImagesDrawOnlyWithViewsOrdinaryLightsLeave)
{
    ShadowResidency residency;
    const std::vector images{ Carried(101) };
    std::vector<SpotShadowRequest> ordinary = OrdinaryLights(3);
    ShadowResidencyBudgets budgets{ .MaxViewsPerFrame = 3 };
    residency.Update(ordinary, {}, {}, budgets, images);
    EXPECT_EQ(residency.ScheduledViews().size(), 3u);
    EXPECT_EQ(residency.Grants().size(), 3u);
    EXPECT_TRUE(residency.LightImageGrants().empty()) << "a tile never drawn is never sampled";

    residency.Update(ordinary, {}, {}, budgets, images);
    EXPECT_EQ(residency.ScheduledViews().size(), 1u) << "the others are cached, so a view is left for it";
    EXPECT_EQ(residency.LightImageGrants().size(), 1u);
}

TEST(LightImageShadowSlots, WhatMovesInEitherRoomRedrawsTheImage)
{
    ShadowResidency residency;
    const std::vector images{ Carried(1) };
    residency.Update({}, {}, {}, kNoViewLimit, images);
    const auto redrawnBy = [&](const Vec3d& moved) {
        const std::vector events{ MovedAt(moved) };
        residency.Update({}, {}, events, kNoViewLimit, images);
        return !residency.ScheduledViews().empty();
    };
    EXPECT_TRUE(redrawnBy(kRoomEnd.Origin + kRoomEnd.Normal * 1.5f)) << "between the light and the near opening";
    EXPECT_TRUE(redrawnBy(kHallEnd.Origin + kHallEnd.Normal * 2.0f)) << "past the far opening";
    EXPECT_FALSE(redrawnBy(kHallEnd.Origin - kHallEnd.Normal * 1.5f)) << "where the image stands, behind the wall";
    EXPECT_FALSE(redrawnBy(kRoomEnd.Origin - kRoomEnd.Normal * 1.5f));
    EXPECT_FALSE(redrawnBy(kRoomEnd.Origin + kRoomEnd.Normal * 1.5f + kRoomEnd.Right * 8.0f));
}

TEST(LightImageShadowSlots, ALinkThatMovesRedrawsEvenAStaticLightsImage)
{
    for (const ShadowUpdatePolicy policy : { ShadowUpdatePolicy::OnChange, ShadowUpdatePolicy::Static })
    {
        ShadowResidency residency;
        residency.Update({}, {}, {}, kNoViewLimit, std::vector{ Carried(1, policy) });
        ASSERT_EQ(residency.LightImageGrants().size(), 1u);
        const ApertureFrame moved = LinkedViewTestScene::Aperture(kHallEnd.Origin + Vec3d{ 0.5f, 0.0f, 0.0f }, 0.0f);
        residency.Update({}, {}, {}, kNoViewLimit, std::vector{ Carried(1, policy, moved) });
        EXPECT_EQ(residency.ScheduledViews().size(), 1u);
        EXPECT_EQ(residency.LightImageGrants().size(), 1u) << "its tile is drawn again in place";
    }
}

TEST(LightImageShadowSlots, AnImageNoLongerCarriedFreesItsSlotAtOnce)
{
    ShadowResidency residency;
    residency.Update({}, {}, {}, kNoViewLimit, std::vector{ Carried(1) });
    ASSERT_EQ(residency.LiveLightImageSlotCount(), 1u);
    residency.Update({}, {}, {}, kNoViewLimit);
    EXPECT_EQ(residency.LiveLightImageSlotCount(), 0u);
    EXPECT_TRUE(residency.LightImageGrants().empty());
    EXPECT_EQ(residency.SlotHighWater(), 0u);
    EXPECT_FALSE(residency.HasOnChangeSlots()) << "nothing is left to walk the casters for";

    const std::vector whole{ Ordinary(1, ShadowUpdatePolicy::OnChange, kSpotShadowAtlasExtent / 2),
                             Ordinary(2, ShadowUpdatePolicy::OnChange, kSpotShadowAtlasExtent / 2),
                             Ordinary(3, ShadowUpdatePolicy::OnChange, kSpotShadowAtlasExtent / 2),
                             Ordinary(4, ShadowUpdatePolicy::OnChange, kSpotShadowAtlasExtent / 2) };
    residency.Update(whole, {}, {}, kNoViewLimit);
    for (const SpotShadowGrant& grant : residency.Grants())
        EXPECT_EQ(residency.SlotInfo(grant.SlotIndex).Allocation.Size, kSpotShadowAtlasExtent / 2);
}

TEST(LightImageShadowSlots, ATileKeptForALightOutOfSightIsTakenOnlyAfterAWhile)
{
    ShadowResidency residency;
    residency.Update(OrdinaryLights(kMaxSpotShadows), {}, {}, kNoViewLimit);
    const std::vector images{ Carried(101) };
    for (std::uint32_t frame = 1; frame < ShadowResidency::kUnrequestedFramesBeforeImageTakesSlot; ++frame)
    {
        residency.Update({}, {}, {}, kNoViewLimit, images);
        ASSERT_TRUE(residency.LightImageGrants().empty()) << frame;
        ASSERT_EQ(residency.LiveSpotSlotCount(), kMaxSpotShadows);
    }
    residency.Update({}, {}, {}, kNoViewLimit, images);
    EXPECT_EQ(residency.LightImageGrants().size(), 1u);
    EXPECT_EQ(residency.LiveSpotSlotCount(), kMaxSpotShadows - 1) << "one, not all of them";
}

TEST(LightImageShadowSlots, AViewThatFailedToRecordIsWithheldAndDrawnAgain)
{
    ShadowResidency residency;
    const std::vector images{ Carried(1) };
    residency.Update({}, {}, {}, kNoViewLimit, images);
    residency.MarkViewFailed(residency.LightImageGrants()[0].SlotIndex);
    EXPECT_TRUE(residency.LightImageGrants().empty());
    residency.Update({}, {}, {}, kNoViewLimit, images);
    EXPECT_EQ(residency.ScheduledViews().size(), 1u);
    EXPECT_EQ(residency.LightImageGrants().size(), 1u);
}

TEST(LightImageShadowSlots, AnImageIsGrantedNothingWithNoSlotsToSpend)
{
    ShadowResidency residency;
    const std::vector images{ Carried(1) };
    residency.Update({}, {}, {}, ShadowResidencyBudgets{ .MaxSlots = 0, .MaxViewsPerFrame = 0 }, images);
    EXPECT_TRUE(residency.LightImageGrants().empty());
    EXPECT_TRUE(residency.ScheduledViews().empty());
    EXPECT_EQ(residency.LiveLightImageSlotCount(), 0u);
    EXPECT_EQ(residency.FrameStats().LightImages.DeniedRequests, 1u);
}

// shadows.md, "Lights carried through links": the stats count tiles held, as the pools' do; the report of
// the frame (LightImageShadowReport) counts the images drawn without a shadow.
TEST(LightImageShadowSlots, AnImageHoldingATileNotYetDrawnCountsAsHeld)
{
    ShadowResidency residency;
    const std::vector images{ Carried(1) };
    residency.Update(std::vector{ Ordinary(1) }, {}, {}, ShadowResidencyBudgets{ .MaxViewsPerFrame = 1 }, images);
    EXPECT_TRUE(residency.LightImageGrants().empty()) << "the one view went to the ordinary light";
    EXPECT_EQ(residency.FrameStats().LightImages.HeldRequests, 1u);
    EXPECT_EQ(residency.FrameStats().LightImages.DeniedRequests, 0u);
}

TEST(LightImageShadowSlots, InvalidateAllDrawsAnImagesTileAgainInPlace)
{
    ShadowResidency residency;
    const std::vector images{ Carried(1, ShadowUpdatePolicy::Static) };
    residency.Update({}, {}, {}, kNoViewLimit, images);
    ASSERT_EQ(residency.LightImageGrants().size(), 1u);
    const SpotShadowGrant granted = residency.LightImageGrants()[0];
    residency.Update({}, {}, {}, kNoViewLimit, images);
    ASSERT_TRUE(residency.ScheduledViews().empty()) << "a Static light is not drawn again of itself";

    residency.InvalidateAll();
    residency.Update({}, {}, {}, kNoViewLimit, images);
    ASSERT_EQ(residency.ScheduledViews().size(), 1u);
    EXPECT_EQ(residency.ScheduledViews()[0].SlotIndex, granted.SlotIndex);
    ASSERT_EQ(residency.LightImageGrants().size(), 1u);
    EXPECT_EQ(residency.LightImageGrants()[0].SlotIndex, granted.SlotIndex);
}

TEST(LightImageShadowSlots, ResetEmptiesTheImagesSlotsAndGivesBackTheirTiles)
{
    ShadowResidency residency;
    residency.Update({}, {}, {}, kNoViewLimit, std::vector{ Carried(1), Carried(2) });
    ASSERT_EQ(residency.LiveLightImageSlotCount(), 2u);

    residency.Reset();
    EXPECT_EQ(residency.LiveLightImageSlotCount(), 0u);
    EXPECT_TRUE(residency.LightImageGrants().empty());
    EXPECT_EQ(residency.SlotHighWater(), 0u);
    EXPECT_EQ(residency.FrameStats().LightImages.HeldRequests, 0u);
    EXPECT_FALSE(residency.HasOnChangeSlots());

    residency.Update(OrdinaryLights(4, kSpotShadowAtlasExtent / 2), {}, {}, kNoViewLimit);
    EXPECT_EQ(residency.Grants().size(), 4u) << "the atlas is whole again";
}

TEST(LightImageShadowSlots, AnImageTheAtlasHasNoRoomForLosesItsTileThoughSlotsRemain)
{
    ShadowResidency residency;
    const std::vector images{ Carried(101) };
    residency.Update({}, {}, {}, kNoViewLimit, images);
    ASSERT_EQ(residency.LightImageGrants().size(), 1u);

    residency.Update(OrdinaryLights(4, kSpotShadowAtlasExtent / 2), {}, {}, kNoViewLimit, images);
    EXPECT_EQ(residency.Grants().size(), 4u);
    EXPECT_TRUE(residency.LightImageGrants().empty());
    EXPECT_EQ(residency.LiveLightImageSlotCount(), 0u);
    EXPECT_LT(residency.LiveSpotSlotCount(), kMaxSpotShadows) << "it was the atlas that was full, not the slots";
}

// Three of the atlas's quarters are an ordinary light's each, and the fourth is filled by three images of half a
// quarter and a fourth of a smaller one, so the last image, which asks for a quarter, gets the smallest tile.
TEST(LightImageShadowSlots, AnImageGrantedASmallerTileDrawsAtItsSizeAndAsksForTheFullOneAgain)
{
    constexpr std::uint32_t kQuarter = kSpotShadowAtlasExtent / 2;
    const auto asking = [](std::uint32_t light, std::uint32_t tileSize) {
        return Carried(light, ShadowUpdatePolicy::OnChange, kHallEnd, tileSize);
    };
    const std::vector crowded{ asking(1, kQuarter / 2), asking(2, kQuarter / 2), asking(3, kQuarter / 2),
                               asking(4, kSpotShadowMinTileExtent), asking(5, kQuarter) };
    const auto tileOf = [](const ShadowResidency& residency, std::uint32_t light) {
        for (const SpotShadowGrant& grant : residency.LightImageGrants())
            if (grant.LightIndex == light)
                return residency.SlotInfo(grant.SlotIndex).Allocation;
        return ShadowAtlasAllocation{};
    };

    ShadowResidency residency;
    residency.Update(OrdinaryLights(3, kQuarter), {}, {}, kNoViewLimit, crowded);
    ASSERT_EQ(residency.LightImageGrants().size(), 5u);
    const ShadowAtlasAllocation smaller = tileOf(residency, 5);
    EXPECT_EQ(smaller.Size, kSpotShadowMinTileExtent);
    const auto drawn = std::ranges::find_if(residency.ScheduledViews(), [&](const SpotShadowViewJob& view) {
        return view.Allocation == smaller && view.CarriedThrough.has_value();
    });
    ASSERT_NE(drawn, residency.ScheduledViews().end()) << "drawn into the tile it got";
    EXPECT_NEAR(residency.SlotRecord(drawn->SlotIndex).SamplingParams.X,
                crowded[4].SamplingParams.X * static_cast<float>(kSpotShadowInnerExtent)
                    / static_cast<float>(smaller.Size - 2u * kSpotShadowGuardTexels),
                1.0e-6f)
        << "its receiver's offset is in the texels it got";

    residency.Update(OrdinaryLights(3, kQuarter), {}, {}, kNoViewLimit, crowded);
    EXPECT_TRUE(residency.ScheduledViews().empty()) << "no room for more, so it stays as it was";
    EXPECT_EQ(tileOf(residency, 5), smaller);

    residency.Update(OrdinaryLights(3, kQuarter), {}, {}, kNoViewLimit, std::span(crowded).last(1));
    ASSERT_EQ(residency.LightImageGrants().size(), 1u);
    EXPECT_EQ(tileOf(residency, 5).Size, kQuarter) << "the others went, and it has the room it asked for";
    ASSERT_EQ(residency.ScheduledViews().size(), 1u) << "its map is drawn again, where it now is";
    EXPECT_EQ(residency.ScheduledViews()[0].Allocation, tileOf(residency, 5));
}

TEST(LightImageShadowSlots, ImagesTakeNoMoreViewsThanTheOrdinaryLightsLeaveWhateverTheReserve)
{
    ShadowResidency residency;
    const std::vector ordinary{ Ordinary(1, ShadowUpdatePolicy::EveryFrame) };
    const std::vector images{ Carried(1), Carried(2), Carried(3) };
    residency.Update(ordinary, {}, {}, kNoViewLimit, images);
    ASSERT_EQ(residency.LightImageGrants().size(), 3u);

    const std::vector events{ MovedAt(kRoomEnd.Origin + kRoomEnd.Normal * 1.5f) };
    const ShadowResidencyBudgets threeViews{ .MaxViewsPerFrame = 3, .MinInvalidatedViewsPerFrame = 5 };
    residency.Update(ordinary, {}, events, threeViews, images);
    EXPECT_EQ(residency.ScheduledViews().size(), 3u) << "the ordinary light's, and two of the three images'";
    EXPECT_EQ(residency.LightImageGrants().size(), 3u) << "the one waiting serves its cached map";
}
