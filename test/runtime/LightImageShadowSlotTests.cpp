#include "LightImageTestScene.h"

#include <render/ShadowResidency.h>

#include <gtest/gtest.h>

#include <cstdint>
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

SpotShadowRequest Carried(std::uint32_t light, ShadowUpdatePolicy policy = ShadowUpdatePolicy::OnChange,
                          const ApertureFrame& far = kHallEnd)
{
    const auto image = CarryLightThroughLink(RenderEntityKey{ .Entity = EntityId{ light, 1 } },
                                             MakePointGpuLight(kInFrontOfRoomEnd, PointOf()), Way(kRoomEnd, far),
                                             LightShadowSettings{ .Policy = policy });
    return *image->Shadow;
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
    EXPECT_EQ(granted.LightIndex, 0u);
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
    EXPECT_EQ(residency.LightImageGrants()[0].LightIndex, 0u) << "the stronger image has the one slot left";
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
    for (std::uint32_t frame = 1; frame < ShadowResidency::kStealOutscoredFrames; ++frame)
    {
        residency.Update({}, {}, {}, kNoViewLimit, images);
        ASSERT_TRUE(residency.LightImageGrants().empty()) << frame;
        ASSERT_EQ(residency.LiveSlotCount(), kMaxSpotShadows);
    }
    residency.Update({}, {}, {}, kNoViewLimit, images);
    EXPECT_EQ(residency.LightImageGrants().size(), 1u);
    EXPECT_EQ(residency.LiveSlotCount(), kMaxSpotShadows - 1) << "one, not all of them";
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
