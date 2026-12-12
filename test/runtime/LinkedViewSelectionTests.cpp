#include "LinkedViewTestScene.h"

#include "AllocationCounter.h"

#include <ecs/World.h>
#include <render/LinkedViewCamera.h>
#include <render/LinkedViewSelection.h>
#include <render/PointLightComponent.h>
#include <render/RenderLight.h>
#include <render/SpotLightComponent.h>
#include <render/extract/LightExtractionSystem.h>
#include <world/RuntimeWorld.h>
#include <world/transform/TransformComponents.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <vector>

using namespace LinkedViewTestScene;

namespace
{
constexpr StoragePartitionId kRoom{ 3 };
constexpr StoragePartitionId kHall{ 4 };
constexpr StoragePartitionId kCellar{ 5 };

// The eye stands at z = 6 looking down -Z at a row of apertures facing it.
const CameraRenderData kEye = Eye(Vec3d{ 0.0f, 1.5f, 6.0f }, 0.0f);

ApertureFrame Facing(float x, float z = 0.0f, Vec2d half = Vec2d{ 1.0f, 1.5f })
{
    return Aperture(Vec3d{ x, 1.5f, z }, 180.0f, half);
}

ApertureFrame Elsewhere(float x)
{
    return Aperture(Vec3d{ x, 1.5f, -80.0f }, 0.0f);
}

std::vector<LinkedViewKey> KeysOf(std::span<const LinkedViewRequest> requests)
{
    std::vector<LinkedViewKey> keys;
    for (const LinkedViewRequest& request : requests)
        keys.push_back(request.Key);
    return keys;
}
} // namespace

TEST(LinkedViewSelection, NoLinksAskForNothingAndAllocateNothing)
{
    LinkedViewSelection selection;
    const std::size_t before = AllocationCount();
    selection.Select({}, {}, kEye, LinkedViewSettings{}, {});
    EXPECT_EQ(AllocationCount(), before);
    EXPECT_TRUE(selection.Requests().empty());
    EXPECT_TRUE(selection.Chosen().empty());
    EXPECT_TRUE(selection.Flat().empty());
}

TEST(LinkedViewSelection, AnApertureInViewAsksForAView)
{
    const std::vector<ResolvedLink> links{ Link(7, Facing(0.0f), Elsewhere(40.0f), kRoom, kHall) };
    LinkedViewSelection selection;
    selection.Select(links, {}, kEye, LinkedViewSettings{}, {});
    ASSERT_EQ(selection.Chosen().size(), 1u);
    const LinkedViewRequest& request = selection.Chosen()[0];
    EXPECT_EQ(request.Key, (LinkedViewKey{ LinkId{ 7 }, DockSide::A }));
    EXPECT_EQ(request.FarPartition, kHall);
    EXPECT_EQ(request.FarZone, links[0].ZoneB);
    EXPECT_GT(request.Area, 0.0f);
    EXPECT_FALSE(request.NearVolume);
    EXPECT_TRUE(selection.Flat().empty());
}

TEST(LinkedViewSelection, AnApertureBehindTheEyeOrFacingAwayAsksForNothing)
{
    const std::vector<ResolvedLink> links{
        Link(1, Aperture(Vec3d{ 0.0f, 1.5f, 10.0f }, 0.0f), Elsewhere(40.0f), kRoom, kHall),
        Link(2, Aperture(Vec3d{ 3.0f, 1.5f, 0.0f }, 0.0f), Elsewhere(50.0f), kRoom, kHall),
    };
    LinkedViewSelection selection;
    selection.Select(links, {}, kEye, LinkedViewSettings{}, {});
    EXPECT_TRUE(selection.Requests().empty());
    EXPECT_TRUE(selection.Flat().empty());
}

TEST(LinkedViewSelection, AnEyeWithinThePlaneToleranceOfAnApertureStillSeesIt)
{
    const std::vector<ResolvedLink> links{ Link(7, Facing(0.0f), Elsewhere(40.0f), kRoom, kHall) };
    constexpr float tolerance = ApertureTolerance::PlaneSide;
    for (const float inFront : { 2.0f * tolerance, tolerance, 0.5f * tolerance, 0.0f, -0.5f * tolerance, -tolerance })
    {
        LinkedViewSelection selection;
        selection.Select(links, {}, Eye(Vec3d{ 0.0f, 1.5f, inFront }, 0.0f), LinkedViewSettings{}, {});
        EXPECT_EQ(selection.Chosen().size(), 1u) << inFront << " m in front";
    }
    LinkedViewSelection selection;
    selection.Select(links, {}, Eye(Vec3d{ 0.0f, 1.5f, -2.0f * tolerance }, 0.0f), LinkedViewSettings{}, {});
    EXPECT_TRUE(selection.Requests().empty()) << "behind the plane";
}

TEST(LinkedViewSelection, AnApertureOutsideTheFrustumAsksForNothing)
{
    const std::vector<ResolvedLink> links{ Link(1, Facing(60.0f), Elsewhere(40.0f), kRoom, kHall) };
    LinkedViewSelection selection;
    selection.Select(links, {}, kEye, LinkedViewSettings{}, {});
    EXPECT_TRUE(selection.Requests().empty());
}

TEST(LinkedViewSelection, BelowTheAreaThresholdTheApertureIsDrawnFlat)
{
    const std::vector<ResolvedLink> links{
        Link(1, Facing(0.0f, -200.0f, Vec2d{ 0.1f, 0.1f }), Elsewhere(40.0f), kRoom, kHall) };
    LinkedViewSelection selection;
    selection.Select(links, {}, kEye, LinkedViewSettings{ .MaxViews = 2, .MinArea = 0.01f },
                     {});
    EXPECT_TRUE(selection.Requests().empty());
    ASSERT_EQ(selection.Flat().size(), 1u);
    EXPECT_EQ(selection.Flat()[0], links[0].FrameA);
}

TEST(LinkedViewSelection, AOneWayLinkShowsNoViewIntoItsExit)
{
    // A traveller enters B and leaves A; the eye looks into A.
    const std::vector<ResolvedLink> links{ Link(1, Facing(0.0f), Elsewhere(40.0f), kRoom, kHall, DockDirectionBToA) };
    LinkedViewSelection selection;
    selection.Select(links, {}, kEye, LinkedViewSettings{}, {});
    EXPECT_TRUE(selection.Requests().empty());
    ASSERT_EQ(selection.Flat().size(), 1u);
}

TEST(LinkedViewSelection, AFarZoneOutsideTheVisibleSetIsDrawnFlat)
{
    std::vector<ResolvedLink> links{ Link(1, Facing(0.0f), Elsewhere(40.0f), kRoom, kHall) };
    links[0].ParticipationB.Visible = false;
    LinkedViewSelection selection;
    selection.Select(links, {}, kEye, LinkedViewSettings{}, {});
    EXPECT_TRUE(selection.Requests().empty());
    EXPECT_EQ(selection.Flat().size(), 1u);

    // And a near end whose own zone is not visible is not drawn at all.
    links[0].ParticipationA.Visible = false;
    links[0].ParticipationB.Visible = true;
    selection.Select(links, {}, kEye, LinkedViewSettings{}, {});
    EXPECT_TRUE(selection.Requests().empty());
    EXPECT_TRUE(selection.Flat().empty());
}

TEST(LinkedViewSelection, AnEndWaitingOnItsOtherZoneIsDrawnFlat)
{
    const std::vector<WaitingLinkEnd> waiting{
        WaitingLinkEnd{ .Id = LinkId{ 3 }, .Side = DockSide::A, .Zone = ZoneId{ 9 }, .Frame = Facing(0.0f),
                        .Participation = { .Visible = true } },
        WaitingLinkEnd{ .Id = LinkId{ 4 }, .Side = DockSide::A, .Zone = ZoneId{ 9 }, .Frame = Facing(2.0f),
                        .Participation = { .Visible = false } },
    };
    LinkedViewSelection selection;
    selection.Select({}, waiting, kEye, LinkedViewSettings{}, {});
    EXPECT_TRUE(selection.Requests().empty());
    ASSERT_EQ(selection.Flat().size(), 1u);
    EXPECT_EQ(selection.Flat()[0], waiting[0].Frame);
}

TEST(LinkedViewSelection, PastTheCapTheLowestRankedAreDrawnFlatAndCounted)
{
    // Four apertures side by side; nearer the eye is larger on screen.
    const std::vector<ResolvedLink> links{
        Link(1, Facing(-3.0f, -6.0f), Elsewhere(40.0f), kRoom, kHall),
        Link(2, Facing(-1.0f, 0.0f), Elsewhere(50.0f), kRoom, kHall),
        Link(3, Facing(1.0f, -2.0f), Elsewhere(60.0f), kRoom, kHall),
        Link(4, Facing(3.0f, -10.0f), Elsewhere(70.0f), kRoom, kHall),
    };
    LinkedViewSelection selection;
    selection.Select(links, {}, kEye, LinkedViewSettings{ .MaxViews = 2 }, {});
    ASSERT_EQ(selection.Requests().size(), 4u);
    EXPECT_EQ(KeysOf(selection.Chosen()),
              (std::vector<LinkedViewKey>{ { LinkId{ 2 }, DockSide::A }, { LinkId{ 3 }, DockSide::A } }));
    EXPECT_EQ(KeysOf(selection.OverCap()),
              (std::vector<LinkedViewKey>{ { LinkId{ 1 }, DockSide::A }, { LinkId{ 4 }, DockSide::A } }));

    // One past the cap and at it.
    selection.Select(links, {}, kEye, LinkedViewSettings{ .MaxViews = 3 }, {});
    EXPECT_EQ(selection.Chosen().size(), 3u);
    EXPECT_EQ(selection.OverCap().size(), 1u);
    selection.Select(links, {}, kEye, LinkedViewSettings{ .MaxViews = 4 }, {});
    EXPECT_EQ(selection.Chosen().size(), 4u);
    EXPECT_TRUE(selection.OverCap().empty());
    selection.Select(links, {}, kEye, LinkedViewSettings{ .MaxViews = 0 }, {});
    EXPECT_TRUE(selection.Chosen().empty());
    EXPECT_EQ(selection.OverCap().size(), 4u);
}

TEST(LinkedViewSelection, ZonesLoadedTheOtherWayRoundChooseTheSameViews)
{
    // Load order decides which storage partition a zone gets; rank must not see it.
    const auto links = [](StoragePartitionId near, StoragePartitionId far) {
        return std::vector<ResolvedLink>{
            Link(1, Facing(-3.0f, -6.0f), Elsewhere(40.0f), near, far),
            Link(2, Facing(-1.0f, -4.0f), Elsewhere(50.0f), far, near),
            Link(3, Facing(1.0f, -4.0f), Elsewhere(60.0f), near, kCellar),
            Link(4, Facing(3.0f, -6.0f), Elsewhere(70.0f), far, kCellar),
        };
    };
    LinkedViewSelection first;
    LinkedViewSelection second;
    const std::vector<ResolvedLink> loadedFirst = links(kRoom, kHall);
    const std::vector<ResolvedLink> loadedSecond = links(kHall, kRoom);
    first.Select(loadedFirst, {}, kEye, LinkedViewSettings{ .MaxViews = 2 }, {});
    second.Select(loadedSecond, {}, kEye, LinkedViewSettings{ .MaxViews = 2 }, {});
    EXPECT_EQ(KeysOf(first.Chosen()), KeysOf(second.Chosen()));
    EXPECT_EQ(KeysOf(first.Requests()), KeysOf(second.Requests()));
    // Equal areas fall to the lower link id.
    EXPECT_EQ(KeysOf(first.Chosen()),
              (std::vector<LinkedViewKey>{ { LinkId{ 2 }, DockSide::A }, { LinkId{ 3 }, DockSide::A } }));
}

TEST(LinkedViewSelection, RankPutsTheNearVolumeFirstThenAreaThenLastFramesViews)
{
    LinkedViewRequest small{ .Key = { LinkId{ 1 }, DockSide::A }, .Area = 0.1f };
    LinkedViewRequest large{ .Key = { LinkId{ 2 }, DockSide::A }, .Area = 0.4f };
    LinkedViewRequest touching{ .Key = { LinkId{ 3 }, DockSide::B }, .Area = 0.05f, .NearVolume = true };
    EXPECT_TRUE(RanksAhead(touching, large));
    EXPECT_TRUE(RanksAhead(large, small));
    EXPECT_FALSE(RanksAhead(small, large));

    LinkedViewRequest held = small;
    held.Key = { LinkId{ 9 }, DockSide::B };
    held.HeldLastFrame = true;
    EXPECT_TRUE(RanksAhead(held, small));

    LinkedViewRequest sideB = small;
    sideB.Key.Near = DockSide::B;
    EXPECT_TRUE(RanksAhead(small, sideB));
    EXPECT_FALSE(RanksAhead(sideB, small));

    // A held request keeps the view against one up to kHeldViewAreaMargin larger.
    LinkedViewRequest larger = small;
    larger.Key = { LinkId{ 2 }, DockSide::A };
    larger.Area = small.Area * 1.2f;
    EXPECT_TRUE(RanksAhead(held, larger));
    larger.Area = small.Area * 1.3f;
    EXPECT_TRUE(RanksAhead(larger, held));
}

// Two apertures of nearly one size at the cap: as the eye drifts, the larger
// one changes. The one that drew last frame keeps the view rather than trading
// it every frame.
TEST(LinkedViewSelection, TheViewStaysWithLastFramesApertureWhileTheirSizesCross)
{
    const std::vector<ResolvedLink> links{
        Link(1, Facing(-1.5f, -4.0f), Elsewhere(40.0f), kRoom, kHall),
        Link(2, Facing(1.5f, -4.0f), Elsewhere(50.0f), kRoom, kHall),
    };
    LinkedViewSelection selection;
    LinkedViewKey held{};
    std::uint32_t changes = 0;
    for (int frame = 0; frame < 9; ++frame)
    {
        // Turns a little either way, so each aperture is the larger on screen in turn.
        const float sway = (frame % 2 == 0 ? 1.0f : -1.0f) * 4.0f;
        const CameraRenderData eye = Eye(Vec3d{ 0.0f, 1.5f, 6.0f }, sway);
        selection.Select(links, {}, eye, LinkedViewSettings{ .MaxViews = 1 },
                         frame == 0 ? std::span<const LinkedViewKey>{} : std::span<const LinkedViewKey>(&held, 1));
        ASSERT_EQ(selection.Chosen().size(), 1u);
        const LinkedViewRequest& other = selection.OverCap()[0];
        if (frame == 0)
        {
            ASSERT_NE(selection.Chosen()[0].Area, other.Area) << "the sway makes one strictly larger";
        }
        if (frame > 0 && !(selection.Chosen()[0].Key == held))
            ++changes;
        held = selection.Chosen()[0].Key;
    }
    EXPECT_EQ(changes, 0u) << "without the margin the view would move every frame";
}

TEST(LinkedViewSelection, AViewMeetsTheOtherEndOfItsLinkAsAFlatSurfaceAndAsksForNoView)
{
    // A same-zone pair facing each other, the eye between them looking into the near end.
    const ApertureFrame near = Facing(0.0f);
    const ApertureFrame far = Aperture(Vec3d{ 0.0f, 1.5f, 12.0f }, 0.0f);
    const std::vector<ResolvedLink> links{ Link(1, near, far, kRoom, kRoom) };
    LinkedViewSelection selection;
    selection.Select(links, {}, kEye, LinkedViewSettings{}, {});
    ASSERT_EQ(selection.Chosen().size(), 1u);

    const LinkedViewRequest& request = selection.Chosen()[0];
    const CameraRenderData carried = CarryCameraThroughLink(kEye, request.Mapping, request.Far);
    std::vector<ApertureFrame> seen;
    CollectAperturesSeenInView(links, {}, carried, request.FarZone, seen);
    // The carried eye stands behind the far end, looking out of it back at the near one.
    ASSERT_EQ(seen.size(), 1u);
    EXPECT_EQ(seen[0], near);

    std::vector<ApertureFrame> elsewhere;
    CollectAperturesSeenInView(links, {}, carried, ZoneId{ 0x999 }, elsewhere);
    EXPECT_TRUE(elsewhere.empty());
}

TEST(LinkedViewSelection, AViewFromAnEyeOnTheNearPlaneDoesNotMeetItsOwnFarEnd)
{
    const std::vector<ResolvedLink> links{ Link(1, Facing(0.0f), Elsewhere(40.0f), kRoom, kHall) };
    for (const float inFront : { 0.9f * ApertureTolerance::PlaneSide, 0.0f, -0.9f * ApertureTolerance::PlaneSide })
    {
        const CameraRenderData eye = Eye(Vec3d{ 0.0f, 1.5f, inFront }, 0.0f);
        LinkedViewSelection selection;
        selection.Select(links, {}, eye, LinkedViewSettings{}, {});
        ASSERT_EQ(selection.Chosen().size(), 1u) << inFront;
        const LinkedViewRequest& request = selection.Chosen()[0];
        const CameraRenderData carried = CarryCameraThroughLink(eye, request.Mapping, request.Far);
        std::vector<ApertureFrame> seen;
        CollectAperturesSeenInView(links, {}, carried, request.FarZone, seen);
        EXPECT_TRUE(seen.empty()) << inFront << ": the far end would cover the view with its flat surface";
    }
}

TEST(LinkedViewSelection, AViewSeesOnlyItsFarZoneAndThePersistentPartition)
{
    const std::vector<ResolvedLink> links{ Link(1, Facing(0.0f), Elsewhere(40.0f), kRoom, kHall) };
    LinkedViewSelection selection;
    selection.Select(links, {}, kEye, LinkedViewSettings{}, {});
    ASSERT_EQ(selection.Chosen().size(), 1u);
    StoragePartitionSet seen;
    PartitionsSeenThrough(selection.Chosen()[0], seen);
    EXPECT_TRUE(seen.Contains(kHall));
    EXPECT_TRUE(seen.Contains(PersistentStoragePartition));
    EXPECT_FALSE(seen.Contains(kRoom));
    EXPECT_FALSE(seen.Contains(kCellar));
}

// Extraction for a view visits only what PartitionsSeenThrough names: lights
// standing in the carried camera's view in other zones are not packed.
TEST(LinkedViewSelection, AViewsLightsComeFromItsFarZoneAndThePersistentPartitionOnly)
{
    const std::vector<ResolvedLink> links{ Link(1, Facing(0.0f), Elsewhere(40.0f), kRoom, kHall) };
    LinkedViewSelection selection;
    selection.Select(links, {}, kEye, LinkedViewSettings{}, {});
    ASSERT_EQ(selection.Chosen().size(), 1u);
    const LinkedViewRequest& request = selection.Chosen()[0];
    const CameraRenderData carried = CarryCameraThroughLink(kEye, request.Mapping, request.Far);

    World world;
    world.RegisterComponent<WorldTransform>();
    world.RegisterComponent<PointLightComponent>();
    world.RegisterComponent<SpotLightComponent>();
    // Every light stands four metres in front of the far end, where the carried camera looks.
    const Vec3d inView = request.Far.Origin + request.Far.Normal * 4.0f;
    const auto place = [&](StoragePartitionId partition, float intensity) {
        const EntityId entity = world.CreateEntity(partition);
        WorldTransform transform{};
        transform.Value.Position = inView;
        world.AddComponent(entity, transform);
        PointLightComponent light{};
        light.Intensity = intensity;
        light.Range = 10.0f;
        world.AddComponent(entity, light);
    };
    place(kHall, 1.0f);
    place(PersistentStoragePartition, 2.0f);
    place(kRoom, 3.0f);
    place(kCellar, 4.0f);

    StoragePartitionSet seen;
    PartitionsSeenThrough(request, seen);
    LightExtractionSystem extractor;
    RenderLightSet lights;
    std::vector<SpotShadowRequest> spots;
    std::vector<PointShadowRequest> points;
    extractor.Extract(world, seen, carried, lights, spots, points);
    EXPECT_EQ(lights.Count, 2u) << "the far zone's light and the persistent one";
}
