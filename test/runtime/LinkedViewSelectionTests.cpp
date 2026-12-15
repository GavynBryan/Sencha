#include "LinkedViewTestScene.h"

#include "AllocationCounter.h"

#include <core/console/ConsoleRegistry.h>
#include <ecs/World.h>
#include <particles/ParticleSystem.h>
#include <render/LinkedViewCamera.h>
#include <render/LinkedViewSelection.h>
#include <render/PointLightComponent.h>
#include <render/RenderLight.h>
#include <render/RenderViewFrame.h>
#include <render/SpotLightComponent.h>
#include <render/extract/LightExtractionSystem.h>
#include <world/RuntimeWorld.h>
#include <world/transform/TransformComponents.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <limits>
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

// Two ends of link `id` facing each other `gap` metres apart in one zone, the near
// one at `nearZ` facing the eye: a corridor of views, each a link deeper.
ResolvedLink FacingPair(std::uint64_t id, float x, float nearZ, float gap, StoragePartitionId zone)
{
    return Link(id, Facing(x, nearZ), Aperture(Vec3d{ x, 1.5f, nearZ + gap }, 0.0f), zone, zone);
}

// Two metres in front of the corridor's near end.
const CameraRenderData kCorridorEye = Eye(Vec3d{ 0.0f, 1.5f, 2.0f }, 0.0f);

bool Inside(const NdcBounds& inner, const NdcBounds& outer)
{
    if (outer.WholeView)
        return true;
    return !inner.WholeView && inner.Min[0] >= outer.Min[0] && inner.Min[1] >= outer.Min[1]
        && inner.Max[0] <= outer.Max[0] && inner.Max[1] <= outer.Max[1];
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
    EXPECT_EQ(selection.Flat()[0].Frame, links[0].FrameA);
    EXPECT_EQ(selection.BelowAreaCount(), 1u);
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
    EXPECT_EQ(selection.Flat()[0].Frame, waiting[0].Frame);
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
    LinkedViewPath held{};
    std::uint32_t changes = 0;
    for (int frame = 0; frame < 9; ++frame)
    {
        // Turns a little either way, so each aperture is the larger on screen in turn.
        const float sway = (frame % 2 == 0 ? 1.0f : -1.0f) * 4.0f;
        const CameraRenderData eye = Eye(Vec3d{ 0.0f, 1.5f, 6.0f }, sway);
        selection.Select(links, {}, eye, LinkedViewSettings{ .MaxViews = 1 },
                         frame == 0 ? std::span<const LinkedViewPath>{} : std::span<const LinkedViewPath>(&held, 1));
        ASSERT_EQ(selection.Chosen().size(), 1u);
        const LinkedViewRequest& other = selection.OverCap()[0];
        if (frame == 0)
        {
            ASSERT_NE(selection.Chosen()[0].Area, other.Area) << "the sway makes one strictly larger";
        }
        if (frame > 0 && !(selection.Chosen()[0].Path == held))
            ++changes;
        held = selection.Chosen()[0].Path;
    }
    EXPECT_EQ(changes, 0u) << "without the margin the view would move every frame";
}

TEST(LinkedViewSelection, OneLinkDeepAViewMeetsTheOtherEndOfItsLinkAsAFlatSurface)
{
    // A same-zone pair facing each other, the eye between them looking into the near end.
    const ApertureFrame near = Facing(0.0f);
    const ApertureFrame far = Aperture(Vec3d{ 0.0f, 1.5f, 12.0f }, 0.0f);
    const std::vector<ResolvedLink> links{ Link(1, near, far, kRoom, kRoom) };
    LinkedViewSelection selection;
    selection.Select(links, {}, kEye, LinkedViewSettings{ .MaxDepth = 1 }, {});
    ASSERT_EQ(selection.Chosen().size(), 1u);
    EXPECT_TRUE(selection.OverCap().empty());

    // The carried eye stands behind the far end, looking out of it back at the near one.
    ASSERT_EQ(selection.Flat().size(), 1u);
    EXPECT_EQ(selection.Flat()[0].SeenBy, 1u);
    EXPECT_EQ(selection.Flat()[0].Frame, near);
    EXPECT_EQ(selection.DepthLimitedCount(), 1u);

    // In another zone the view meets nothing: it draws its far zone only.
    const std::vector<ResolvedLink> apart{ Link(1, near, far, kRoom, kHall) };
    selection.Select(apart, {}, kEye, LinkedViewSettings{ .MaxDepth = 1 }, {});
    ASSERT_EQ(selection.Chosen().size(), 1u);
    EXPECT_TRUE(selection.Flat().empty());
    EXPECT_EQ(selection.DepthLimitedCount(), 0u);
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
        EXPECT_EQ(selection.Requests().size(), 1u) << inFront << ": the far end would ask for a view inside its own";
        EXPECT_TRUE(selection.Flat().empty()) << inFront << ": the far end would cover the view with its flat surface";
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
    const CameraRenderData carried = CarryCameraThroughLink(kEye, kEye.Projection, request.Mapping, request.Far);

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

TEST(LinkedViewSelection, AFacingPairShowsAChainAsDeepAsTheBudgetAndTheDepthAllow)
{
    const std::vector<ResolvedLink> links{ FacingPair(1, 0.0f, 0.0f, 4.0f, kRoom) };
    LinkedViewSelection selection;
    for (std::uint32_t budget = 1; budget <= kMaxLinkedViews; ++budget)
    {
        for (std::uint32_t depth = 1; depth <= kMaxLinkedViewDepth; ++depth)
        {
            selection.Select(links, {}, kCorridorEye, LinkedViewSettings{ .MaxViews = budget, .MaxDepth = depth }, {});
            const std::span<const LinkedViewRequest> chosen = selection.Chosen();
            const std::uint32_t deepest = std::min(budget, depth);
            ASSERT_EQ(chosen.size(), deepest) << budget << " views, " << depth << " deep";
            for (std::size_t view = 0; view < chosen.size(); ++view)
            {
                EXPECT_EQ(chosen[view].Key, (LinkedViewKey{ LinkId{ 1 }, DockSide::A }));
                EXPECT_EQ(chosen[view].Depth, view + 1);
                EXPECT_EQ(chosen[view].SeenBy, view) << "each level is seen in the one before";
                if (view > 0)
                {
                    EXPECT_LT(chosen[view].Area, chosen[view - 1].Area);
                    EXPECT_TRUE(Inside(chosen[view].Screen, chosen[view - 1].Screen));
                    EXPECT_NE(chosen[view].Path, chosen[view - 1].Path) << "one link, a different chain";
                }
            }
            if (budget < depth)
            {
                // One past the budget: the next level asks and is counted as dropped.
                ASSERT_EQ(selection.OverCap().size(), 1u);
                EXPECT_EQ(selection.OverCap()[0].Depth, deepest + 1);
                EXPECT_EQ(selection.OverCap()[0].SeenBy, deepest);
                EXPECT_EQ(selection.DepthLimitedCount(), 0u);
                EXPECT_TRUE(selection.Flat().empty());
            }
            else
            {
                // At the depth: the deepest view draws the next level flat, and it is not a drop.
                EXPECT_TRUE(selection.OverCap().empty());
                EXPECT_EQ(selection.DepthLimitedCount(), 1u);
                ASSERT_EQ(selection.Flat().size(), 1u);
                EXPECT_EQ(selection.Flat()[0].SeenBy, deepest);
            }
        }
    }
}

// Particle detail plans with the renderer's selection and the whole budget: a facing pair
// has a viewer at the carried eye of every level the renderer may draw, whatever its
// render.linked_views.max, and none past the depth.
TEST(LinkedViewParticleViewers, AFacingPairHasAViewerAtEveryLevelTheRendererMayDraw)
{
    const std::vector<ResolvedLink> links{ FacingPair(1, 0.0f, 0.0f, 4.0f, kRoom) };
    LinkedViewSelection particles;
    LinkedViewSelection renderer;
    std::vector<ParticleViewer> viewers;
    for (std::uint32_t depth = 1; depth <= kMaxLinkedViewDepth; ++depth)
    {
        viewers.clear();
        AppendLinkedViewers(particles, links, kCorridorEye, LinkedViewSettings{ .MaxViews = 1, .MaxDepth = depth },
                            viewers);
        ASSERT_EQ(viewers.size(), depth) << "one viewer a level, " << depth << " deep";
        renderer.Select(links, {}, kCorridorEye, LinkedViewSettings{ .MaxViews = kMaxLinkedViews, .MaxDepth = depth },
                        {});
        ASSERT_EQ(renderer.Chosen().size(), depth);
        for (std::size_t level = 0; level < depth; ++level)
        {
            // Each level's eye stands one gap of four metres further back down the corridor.
            EXPECT_NEAR(viewers[level].Position.Z, 2.0f + 4.0f * static_cast<float>(level + 1), 1e-3f) << level;
            EXPECT_NEAR((viewers[level].Position - renderer.Chosen()[level].Camera.Position).Magnitude(), 0.0f, 1e-4f)
                << "the eye the renderer draws level " << level + 1 << " from";
        }
    }
}

// The cvars as ReadLinkedViewSettings takes them: each clamped to its range, counts
// rounded, and a value that is not a number read as the default.
TEST(LinkedViewSettings, EachCvarIsClampedToItsRange)
{
    const LinkedViewSettings defaults;
    const LinkedViewSettings unset = ReadLinkedViewSettings(nullptr);
    EXPECT_EQ(unset.MaxViews, defaults.MaxViews);
    EXPECT_EQ(unset.MaxDepth, defaults.MaxDepth);
    EXPECT_EQ(unset.MinArea, defaults.MinArea);
    EXPECT_EQ(unset.NestedMinArea, defaults.NestedMinArea);

    constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
    struct Row
    {
        double Max;
        double MaxDepth;
        double MinArea;
        double NestedMinArea;
        LinkedViewSettings Expected;
    };
    const Row rows[] = {
        { 9.0, 0.0, -0.5, 2.0, { .MaxViews = 8, .MaxDepth = 1, .MinArea = 0.0f, .NestedMinArea = 1.0f } },
        { -1.0, 9.0, 1.5, -1.0, { .MaxViews = 0, .MaxDepth = 8, .MinArea = 1.0f, .NestedMinArea = 0.0f } },
        { 0.0, 1.0, 0.0, 0.0, { .MaxViews = 0, .MaxDepth = 1, .MinArea = 0.0f, .NestedMinArea = 0.0f } },
        { 8.0, 8.0, 1.0, 1.0, { .MaxViews = 8, .MaxDepth = 8, .MinArea = 1.0f, .NestedMinArea = 1.0f } },
        { 3.6, 2.4, 0.25, 0.002, { .MaxViews = 4, .MaxDepth = 2, .MinArea = 0.25f, .NestedMinArea = 0.002f } },
        { kNaN, kNaN, kNaN, kNaN, defaults },
    };
    for (const Row& row : rows)
    {
        ConsoleRegistry console;
        const auto set = [&](const char* name, double value) {
            ASSERT_TRUE(console.RegisterCVar(
                { .Name = name, .Type = CVarType::Double, .DefaultValue = value, .CurrentValue = value }));
        };
        set("render.linked_views.max", row.Max);
        set("render.linked_views.max_depth", row.MaxDepth);
        set("render.linked_views.min_area", row.MinArea);
        set("render.linked_views.nested_min_area", row.NestedMinArea);
        const LinkedViewSettings read = ReadLinkedViewSettings(&console);
        SCOPED_TRACE(testing::Message() << "max " << row.Max << ", depth " << row.MaxDepth << ", area " << row.MinArea
                                        << ", nested area " << row.NestedMinArea);
        EXPECT_EQ(read.MaxViews, row.Expected.MaxViews);
        EXPECT_EQ(read.MaxDepth, row.Expected.MaxDepth);
        EXPECT_FLOAT_EQ(read.MinArea, row.Expected.MinArea);
        EXPECT_FLOAT_EQ(read.NestedMinArea, row.Expected.NestedMinArea);
    }
}

TEST(LinkedViewSelection, TwoChainsShareTheBudgetBestFirstByArea)
{
    // Two corridors in their own zones. The first's levels stand 6, 10, 14 and 18 m from
    // their eyes and the second's 16 and 20 m, so four views go three and one.
    const std::vector<ResolvedLink> links{
        FacingPair(1, -1.5f, 0.0f, 4.0f, kRoom),
        FacingPair(2, 1.5f, -10.0f, 4.0f, kHall),
    };
    const LinkedViewSettings deepest{ .MaxViews = kMaxLinkedViews, .MaxDepth = kMaxLinkedViewDepth };
    LinkedViewSelection whole;
    whole.Select(links, {}, kEye, deepest, {});
    ASSERT_EQ(whole.Chosen().size(), kMaxLinkedViews);

    std::vector<LinkedViewPath> everyPath;
    for (const LinkedViewRequest& request : whole.Requests())
        everyPath.push_back(request.Path);
    for (const std::span<const LinkedViewPath> held : { std::span<const LinkedViewPath>{},
                                                        std::span<const LinkedViewPath>(everyPath) })
    {
        LinkedViewSelection selection;
        for (std::uint32_t budget = 0; budget <= kMaxLinkedViews; ++budget)
        {
            LinkedViewSettings settings = deepest;
            settings.MaxViews = budget;
            selection.Select(links, {}, kEye, settings, held);
            const std::span<const LinkedViewRequest> chosen = selection.Chosen();
            ASSERT_EQ(chosen.size(), budget);
            for (std::size_t view = 0; view < chosen.size(); ++view)
            {
                EXPECT_LE(chosen[view].SeenBy, view) << "never before the view it is seen in";
                EXPECT_EQ(chosen[view].Path, whole.Chosen()[view].Path) << "a smaller budget keeps the larger one's first views";
                if (view > 0)
                {
                    EXPECT_LE(chosen[view].Area, chosen[view - 1].Area) << "the most screen first";
                }
            }
        }
    }

    // Four views go to both corridors, the nearer taking three.
    LinkedViewSettings four = deepest;
    four.MaxViews = 4;
    LinkedViewSelection selection;
    selection.Select(links, {}, kEye, four, {});
    std::uint32_t nearer = 0;
    for (const LinkedViewRequest& view : selection.Chosen())
        nearer += view.Key.Link == LinkId{ 1 } ? 1u : 0u;
    EXPECT_EQ(nearer, 3u);
}

TEST(LinkedViewSelection, ZonesLoadedTheOtherWayRoundChooseTheSameNestedViews)
{
    const auto links = [](StoragePartitionId first, StoragePartitionId second) {
        return std::vector<ResolvedLink>{
            FacingPair(1, -1.5f, 0.0f, 4.0f, first),
            FacingPair(2, 1.5f, -3.0f, 4.0f, second),
        };
    };
    const LinkedViewSettings settings{ .MaxViews = 6, .MaxDepth = 5 };
    LinkedViewSelection first;
    LinkedViewSelection second;
    const std::vector<ResolvedLink> loadedFirst = links(kRoom, kHall);
    const std::vector<ResolvedLink> loadedSecond = links(kHall, kRoom);
    first.Select(loadedFirst, {}, kEye, settings, {});
    second.Select(loadedSecond, {}, kEye, settings, {});
    ASSERT_EQ(first.Requests().size(), second.Requests().size());
    for (std::size_t index = 0; index < first.Requests().size(); ++index)
    {
        const LinkedViewRequest& a = first.Requests()[index];
        const LinkedViewRequest& b = second.Requests()[index];
        EXPECT_EQ(a.Key, b.Key) << index;
        EXPECT_EQ(a.Path, b.Path) << index;
        EXPECT_EQ(a.SeenBy, b.SeenBy) << index;
        EXPECT_EQ(a.Depth, b.Depth) << index;
        EXPECT_EQ(a.Area, b.Area) << index;
    }
    EXPECT_EQ(first.Chosen().size(), 6u);
}

// One link deep, the selection is the one it was before views nested: the main
// eye's requests ranked and cut at the cap, and every aperture a view meets flat.
TEST(LinkedViewSelection, OneLinkDeepTheMainEyesRequestsAreRankedAndCutAtTheCap)
{
    const std::vector<ResolvedLink> links{
        FacingPair(1, -3.0f, -6.0f, 4.0f, kRoom),
        Link(2, Facing(-1.0f, 0.0f), Elsewhere(50.0f), kRoom, kHall),
        FacingPair(3, 1.0f, -2.0f, 3.0f, kCellar),
        Link(4, Facing(3.0f, -10.0f), Elsewhere(70.0f), kRoom, kHall),
    };
    LinkedViewSelection selection;
    selection.Select(links, {}, kEye, LinkedViewSettings{ .MaxViews = 2, .MaxDepth = 1 }, {});
    ASSERT_EQ(selection.Requests().size(), 4u);
    std::vector<LinkedViewRequest> ranked(selection.Requests().begin(), selection.Requests().end());
    std::ranges::sort(ranked, RanksAhead);
    EXPECT_EQ(KeysOf(selection.Requests()), KeysOf(ranked));
    for (const LinkedViewRequest& request : selection.Requests())
    {
        EXPECT_EQ(request.Depth, 1u);
        EXPECT_EQ(request.SeenBy, kMainEye);
    }
    EXPECT_EQ(KeysOf(selection.Chosen()),
              (std::vector<LinkedViewKey>{ { LinkId{ 2 }, DockSide::A }, { LinkId{ 3 }, DockSide::A } }));
    // The cellar corridor's view meets its own near end, flat.
    EXPECT_EQ(selection.DepthLimitedCount(), 1u);
    ASSERT_EQ(selection.Flat().size(), 1u);
    EXPECT_EQ(selection.Flat()[0].SeenBy, 2u);
    EXPECT_EQ(selection.Flat()[0].Frame, links[2].FrameA);
}

TEST(LinkedViewSelection, TheNestedAreaFloorEndsAChainWhereItsLevelsGrowTooSmall)
{
    const std::vector<ResolvedLink> links{ FacingPair(1, 0.0f, 0.0f, 4.0f, kRoom) };
    LinkedViewSettings settings{ .MaxViews = kMaxLinkedViews, .MaxDepth = kMaxLinkedViewDepth, .NestedMinArea = 0.0f };
    LinkedViewSelection selection;
    selection.Select(links, {}, kCorridorEye, settings, {});
    ASSERT_EQ(selection.Chosen().size(), kMaxLinkedViews);
    const float third = selection.Chosen()[2].Area;
    ASSERT_GT(third, 0.001f) << "the default floor keeps three levels";

    // At the third level's area it is kept; just above, it is drawn flat.
    settings.NestedMinArea = third;
    selection.Select(links, {}, kCorridorEye, settings, {});
    EXPECT_EQ(selection.Chosen().size(), 3u);
    EXPECT_EQ(selection.BelowAreaCount(), 1u);
    ASSERT_EQ(selection.Flat().size(), 1u);
    EXPECT_EQ(selection.Flat()[0].SeenBy, 3u);
    EXPECT_TRUE(selection.OverCap().empty()) << "not a drop";

    settings.NestedMinArea = std::nextafter(third, 1.0f);
    selection.Select(links, {}, kCorridorEye, settings, {});
    EXPECT_EQ(selection.Chosen().size(), 2u);
    EXPECT_EQ(selection.BelowAreaCount(), 1u);

    // It never applies to the main eye's own apertures.
    settings.NestedMinArea = 1.0f;
    selection.Select(links, {}, kCorridorEye, settings, {});
    ASSERT_EQ(selection.Chosen().size(), 1u);
    EXPECT_EQ(selection.Chosen()[0].Depth, 1u);
}
