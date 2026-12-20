// The local collision sets at a link's apertures: what each holds, when they
// exist, and their limits (docs/physics/local-collision.md).

#include "LinkCrossingHost.h"
#include "../support/BenchRecorder.h"

#include <movement/LinkCrossingLog.h>
#include <physics/PhysicsQueries.h>
#include <world/relocation/RelocationSerial.h>

#include <gtest/gtest.h>

#ifdef SENCHA_ENABLE_COOK
#include <assets/cook/CollisionShapeCook.h>
#endif

#include <algorithm>
#include <array>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <optional>
#include <string>
#include <vector>

using namespace LinkCrossingTest;

namespace
{
    RaycastHit Ray(const DoorWorld& fx, StaticCollisionSource source, const Vec3d& from, const Vec3d& direction)
    {
        return PhysicsQueries(fx.Physics).Raycast(from, direction, 3.0f,
                                                  PhysicsQueryFilter{ .StaticCollision = source });
    }

    // `count` small triangles in a row on the floor in front of the room's door, none touching another.
    std::vector<Vec3d> Scatter(std::size_t count)
    {
        std::vector<Vec3d> triangles;
        for (std::size_t index = 0; index < count; ++index)
        {
            const float x = -0.95f + 0.02f * static_cast<float>(index % 95);
            const float z = -1.95f + 0.012f * static_cast<float>(index / 95);
            triangles.push_back(Vec3d(x, -0.2f, z));
            triangles.push_back(Vec3d(x + 0.01f, -0.2f, z));
            triangles.push_back(Vec3d(x, -0.2f, z + 0.01f));
        }
        return triangles;
    }

    PhysicsBodyId AddMesh(DoorWorld& fx, std::span<const Vec3d> triangles)
    {
        BodyDesc desc;
        desc.MeshShape = fx.Shapes.BuildMesh(triangles).Shape;
        desc.Motion = BodyMotion::Static;
        desc.Layer = CollisionLayer::Static;
        return fx.Physics.AddBody(desc);
    }

    Aabb3d Everywhere()
    {
        return Aabb3d(Vec3d(-1.0e4f, -1.0e4f, -1.0e4f), Vec3d(1.0e4f, 1.0e4f, 1.0e4f));
    }

    std::size_t BuiltTriangles(DoorWorld& fx)
    {
        fx.Sets.MarkStale(Everywhere());
        const std::span<const LocalCollisionSets::BuildOutcome> built = fx.Sets.BuildPending();
        EXPECT_EQ(built.size(), 1u);
        return built.empty() ? 0 : built.front().Triangles;
    }
}

// The room's set, for a door set flat on a wall with nothing behind it.
TEST(LocalCollisionSets, AFlushWallsSetIsSolidBesideTheOpeningOpenInItAndFloorsItWhereTheMappingPuts)
{
    DoorWorld fx(Around::FlushWalls);
    (void)fx.Sets.BuildPending();
    const std::optional<StaticCollisionSource> room = fx.Sets.Find({ kDoor, DockSide::A });
    ASSERT_TRUE(room.has_value());
    const Vec3d ahead(0.0f, 0.0f, 1.0f);

    EXPECT_FALSE(Ray(fx, *room, Vec3d(0.0f, 1.0f, -1.0f), ahead).Hit) << "the opening is open";
    EXPECT_TRUE(Ray(fx, StaticCollisionSource{}, Vec3d(0.0f, 1.0f, -1.0f), ahead).Hit) << "the level's wall is not";
    const RaycastHit beside = Ray(fx, *room, Vec3d(2.0f, 1.0f, -1.0f), ahead);
    ASSERT_TRUE(beside.Hit) << "the wall beside the opening is solid";
    EXPECT_NEAR(beside.Distance, 1.0f, 1e-3f);
    const RaycastHit over = Ray(fx, *room, Vec3d(0.0f, 3.5f, -1.0f), ahead);
    ASSERT_TRUE(over.Hit) << "the wall above it is solid";
    EXPECT_NEAR(over.Distance, 1.0f, 1e-3f);

    const RaycastHit floor = Ray(fx, *room, Vec3d(0.0f, 1.5f, 1.0f), Vec3d(0.0f, -1.0f, 0.0f));
    ASSERT_TRUE(floor.Hit) << "the hall's floor, carried behind the room's door";
    EXPECT_NEAR(floor.Distance, 1.5f, 1e-3f);
    EXPECT_FALSE(Ray(fx, *room, Vec3d(0.0f, 1.0f, 1.0f), Vec3d(0.0f, 0.0f, 1.0f)).Hit)
        << "the hall's wall stands behind its door and is not carried";
}

// A floor in front of the plane has a corner on it, where what is carried in behind has an unbroken edge.
TEST(LocalCollisionSets, ACarriedEdgeTakesTheNearFloorsCornersOnlyWhereItCarriesThatFloorOn)
{
    const ApertureFrame frame = MakeApertureFrame(Transform3f::Identity(), Vec2d{ 1.0f, 1.0f });
    const auto at = [&](float right, float ahead, float rise = 0.0f) {
        return frame.Origin + frame.Right * right + frame.Normal * ahead + frame.Up * (rise - 0.5f);
    };
    const Vec3d corner = at(0.3f, 0.0f);
    const SourcedTriangles floor{ .Corners = { at(-0.8f, 0.0f), corner, at(0.0f, 2.0f),
                                               corner, at(0.8f, 0.0f), at(0.0f, 2.0f) },
                                  .Sources = std::vector<TriangleSource>(2) };
    const auto carriedPieces = [&](float rise) {
        const SourcedTriangles beyond{ .Corners = { at(-0.8f, 0.0f), at(0.8f, 0.0f), at(0.0f, 2.0f, rise) },
                                       .Sources = std::vector<TriangleSource>(1) };
        const SourcedTriangles set =
            LocalCollisionTriangles(floor, frame, beyond, frame, ApertureMapping(frame, frame).Rotation);
        return std::ranges::count(set.Sources, true, &TriangleSource::Carried);
    };
    EXPECT_EQ(carriedPieces(0.0f), 2) << "the same floor carried on, so the two share every corner";
    EXPECT_EQ(carriedPieces(2.0f), 1) << "a slope, which a corner on its edge would only give something to catch on";
}

TEST(LocalCollisionSets, SetsAppearAndGoWithTheLinksTransitions)
{
    DoorWorld fx(Around::OpenFloors);
    EXPECT_TRUE(fx.Sets.Holds(kDoor)) << "an active link with both zones in Physics";
    EXPECT_FALSE(fx.Sets.Find({ kDoor, DockSide::A })) << "requested, not yet built";
    (void)fx.Sets.BuildPending();
    EXPECT_TRUE(fx.Sets.Find({ kDoor, DockSide::A }));
    EXPECT_TRUE(fx.Sets.Find({ kDoor, DockSide::B }));
    EXPECT_EQ(fx.Sets.Stats().Alive, 2u);

    ZoneParticipation still = kPlayed;
    still.Physics = false;
    fx.SetParticipation(kHall, still);
    EXPECT_FALSE(fx.Sets.Holds(kDoor)) << "the hall left Physics";
    EXPECT_FALSE(fx.Sets.Find({ kDoor, DockSide::A }));
    EXPECT_EQ(fx.Sets.Stats().Alive, 0u);

    fx.SetParticipation(kHall, kPlayed);
    (void)fx.Sets.BuildPending();
    EXPECT_TRUE(fx.Sets.Find({ kDoor, DockSide::B }));

    ASSERT_TRUE(fx.Runtime.RequestDetach(kHall));
    fx.Runtime.FlushLifecycleRequests();
    (void)fx.Runtime.BeginResidencyProcessing();
    fx.Runtime.FinalizeResidencyProcessing();
    fx.Resolve();
    ASSERT_EQ(fx.Runtime.Entities().GetResource<ResolvedLinks>().Find(kDoor), nullptr);
    EXPECT_FALSE(fx.Sets.Holds(kDoor)) << "the link stopped being active";
    EXPECT_EQ(fx.Sets.Stats().Alive, 0u);
    EXPECT_EQ(fx.Sets.Stats().LinksRemoved, 2u);
}

TEST(LocalCollisionSets, BuildIfPendingBuildsWhatIsWantedAndNothingElse)
{
    DoorWorld fx(Around::OpenFloors);
    fx.Sets.BuildIfPending(LinkId{ kDoor.Value + 1 });
    EXPECT_EQ(fx.Sets.Stats().Alive, 0u) << "a link with no sets wanted";
    fx.Sets.BuildIfPending(kDoor);
    ASSERT_TRUE(fx.Sets.Find({ kDoor, DockSide::A }));
    const PhysicsBodyId built = fx.Sets.Find({ kDoor, DockSide::A })->LocalSet;
    fx.Sets.BuildIfPending(kDoor);
    EXPECT_EQ(fx.Sets.Find({ kDoor, DockSide::A })->LocalSet, built) << "already built";
    fx.Sets.MarkStale(Everywhere());
    fx.Sets.BuildIfPending(kDoor);
    EXPECT_NE(fx.Sets.Find({ kDoor, DockSide::A })->LocalSet, built) << "stale";
}

TEST(LocalCollisionSets, StaticChangesAreRecordedOnlyWhileASetIsHeld)
{
    DoorWorld fx(Around::OpenFloors);
    ASSERT_TRUE(fx.Sets.Holds(kDoor));
    (void)fx.Physics.TakeStaticChanges();
    (void)AddStaticBox(fx.Physics, Vec3d(0.1f, 0.1f, 0.1f), Vec3d(0.0f, 0.5f, -1.0f));
    EXPECT_EQ(fx.Physics.TakeStaticChanges().size(), 1u) << "a held set needs to know what moved under it";

    ZoneParticipation still = kPlayed;
    still.Physics = false;
    fx.SetParticipation(kHall, still);
    ASSERT_FALSE(fx.Sets.Holds(kDoor));
    (void)AddStaticBox(fx.Physics, Vec3d(0.1f, 0.1f, 0.1f), Vec3d(0.0f, 0.5f, -1.5f));
    EXPECT_TRUE(fx.Physics.TakeStaticChanges().empty()) << "with no set held, nothing is recorded";

    fx.SetParticipation(kHall, kPlayed);
    ASSERT_TRUE(fx.Sets.Holds(kDoor));
    (void)fx.Physics.TakeStaticChanges();
    (void)AddStaticBox(fx.Physics, Vec3d(0.1f, 0.1f, 0.1f), Vec3d(0.0f, 0.5f, -2.0f));
    EXPECT_EQ(fx.Physics.TakeStaticChanges().size(), 1u) << "recording resumes with the next held set";

    fx.Sets.Remove(kDoor);
    (void)AddStaticBox(fx.Physics, Vec3d(0.1f, 0.1f, 0.1f), Vec3d(0.0f, 0.5f, -2.5f));
    EXPECT_TRUE(fx.Physics.TakeStaticChanges().empty()) << "removing the last set stops it";
}

// A link whose sets are requested but not built refuses by name, and the
// character stays in front of the door as at a wall.
TEST(LocalCollisionSets, ALinkWithoutSetsRefusesTheCrossingByName)
{
    DoorWorld fx(Around::OpenFloors);
    fx.Movers.RecordSweeps(true);
    const EntityId walker = fx.Character(Vec3d{ 0, 1.0f, -2 }, PersistentStoragePartition);
    for (int tick = 0; tick < 120; ++tick)
    {
        fx.Sets.Remove(kDoor);
        fx.Sets.Request(*fx.Runtime.Entities().GetResource<ResolvedLinks>().Find(kDoor));
        fx.Movers.Reconcile(fx.Runtime.Entities(), fx.Partitions);
        if (MotionRequest* request = fx.Runtime.Entities().TryGet<MotionRequest>(walker))
            request->Velocity = Vec3d(0.0f, -2.0f, 3.0f);
        fx.Movers.Drive(fx.Runtime.Entities(), fx.Partitions, kDt);
        fx.Traversal.CrossRecordedSweeps();
        fx.Traversal.Drain();
    }
    EXPECT_EQ(RelocationSerialOf(fx.Runtime.Entities(), walker), 0u);
    EXPECT_LT(fx.Centre(walker).Z, 0.0f);
    const LinkTraversalStats& stats = EnsureLinkCrossings(fx.Runtime.Entities()).Stats;
    EXPECT_GT(stats.Refusals[static_cast<std::size_t>(CrossingRefusal::NoLocalCollision)], 0u);
    EXPECT_STREQ(CrossingRefusalName(CrossingRefusal::NoLocalCollision), "no local collision");
}

// Committed through the room's door and straddling the hall's, the hall leaves
// Physics: the sets go at once and the character meets the level's geometry.
TEST(LocalCollisionSets, RemovingTheSetsUnderAStraddlerLeavesItOnTheLevelsGeometry)
{
    DoorWorld fx(Around::OpenFloors);
    fx.Movers.RecordSweeps(true);
    const EntityId walker = fx.Character(Vec3d{ 0, 1.0f, -2 }, PersistentStoragePartition);
    for (int tick = 0; tick < 120 && RelocationSerialOf(fx.Runtime.Entities(), walker) == 0; ++tick)
        fx.WalkForward(walker, 1);
    ASSERT_EQ(fx.Runtime.Entities().TryGet<LinkCrossing>(walker)->Phase, CrossingPhase::Committed);

    ZoneParticipation still = kPlayed;
    still.Physics = false;
    fx.SetParticipation(kRoom, still);
    EXPECT_EQ(fx.Sets.Stats().Alive, 0u);
    fx.WalkForward(walker, 30);
    EXPECT_EQ(fx.Runtime.Entities().TryGet<SupportState>(walker)->Kind, SupportKind::Stable)
        << "stands on the hall's floor";
    EXPECT_EQ(RelocationSerialOf(fx.Runtime.Entities(), walker), 1u);
}

// The boundary: one set holding exactly MaxTriangles is built; one more and
// neither is, the link is reported once and refuses its crossings.
TEST(LocalCollisionSets, TheTriangleCapAtItsBoundary)
{
    std::size_t without = 0;
    {
        DoorWorld fx(Around::OpenFloors);
        without = BuiltTriangles(fx);
        ASSERT_GT(without, 0u);
        ASSERT_LT(without, LocalCollisionSets::MaxTriangles);
    }
    const std::size_t room = LocalCollisionSets::MaxTriangles - without;
    {
        DoorWorld fx(Around::OpenFloors);
        (void)AddMesh(fx, Scatter(room));
        EXPECT_EQ(BuiltTriangles(fx), LocalCollisionSets::MaxTriangles);
        EXPECT_TRUE(fx.Sets.Find({ kDoor, DockSide::A }));
        EXPECT_EQ(fx.Sets.Stats().OverTriangleCap, 0u);
        EXPECT_TRUE(fx.Lines.Errors().empty());
    }
    {
        DoorWorld fx(Around::OpenFloors);
        (void)AddMesh(fx, Scatter(room + 1));
        EXPECT_EQ(BuiltTriangles(fx), LocalCollisionSets::MaxTriangles + 1);
        EXPECT_FALSE(fx.Sets.Find({ kDoor, DockSide::A }));
        EXPECT_FALSE(fx.Sets.Find({ kDoor, DockSide::B }));
        EXPECT_EQ(fx.Sets.Stats().OverTriangleCap, 1u);
        EXPECT_EQ(fx.Sets.Stats().Alive, 0u);
        (void)BuiltTriangles(fx);
        EXPECT_EQ(fx.Sets.Stats().OverTriangleCap, 2u) << "counted at every build";
        ASSERT_EQ(fx.Lines.Errors().size(), 1u) << "logged once";
        EXPECT_NE(fx.Lines.Errors()[0].find("solid wall"), std::string::npos) << fx.Lines.Errors()[0];

        fx.Movers.RecordSweeps(true);
        const EntityId walker = fx.Character(Vec3d{ 0, 1.0f, -2 }, PersistentStoragePartition);
        fx.WalkForward(walker, 120);
        EXPECT_EQ(RelocationSerialOf(fx.Runtime.Entities(), walker), 0u);
        const LinkTraversalStats& stats = EnsureLinkCrossings(fx.Runtime.Entities()).Stats;
        EXPECT_GT(stats.Refusals[static_cast<std::size_t>(CrossingRefusal::NoLocalCollision)], 0u);
    }
}

// The boundary: a probe reaching exactly ReachMargin behind the plane uses the
// set; a centimetre further and it meets the level's geometry, counted.
TEST(LocalCollisionSets, TheReachAtItsBoundary)
{
    DoorWorld fx(Around::OpenFloors);
    (void)fx.Sets.BuildPending();
    const StaticCollisionSource room = *fx.Sets.Find({ kDoor, DockSide::A });
    const float margin = LocalCollisionSets::ReachMargin;
    const auto probing = [](float behind) {
        return LocalCollisionMotion{ .Centre = Vec3d(0.0f, 0.9f, -0.1f),
                                     .Swept = Aabb3d(Vec3d(-0.3f, 0.0f, -0.4f), Vec3d(0.3f, 1.8f, 0.2f)),
                                     .Probed = Aabb3d(Vec3d(-0.3f, 0.0f, -0.4f), Vec3d(0.3f, 1.8f, behind)) };
    };

    const LocalCollisionSets& sets = fx.Sets;
    const LocalCollisionChoice within = sets.Choose(std::nullopt, probing(margin));
    EXPECT_EQ(within.Source, room);
    EXPECT_FALSE(within.BeyondReach);
    const LocalCollisionChoice past = sets.Choose(std::nullopt, probing(margin + 0.01f));
    EXPECT_EQ(past.Source, StaticCollisionSource{});
    EXPECT_TRUE(past.BeyondReach);
    const LocalCollisionChoice heldPast = sets.Choose(LocalCollisionKey{ kDoor, DockSide::A }, probing(margin + 0.01f));
    EXPECT_EQ(heldPast.Source, StaticCollisionSource{});
    EXPECT_TRUE(heldPast.BeyondReach);

    LocalCollisionMotion shortOfThePlane = probing(margin + 0.01f);
    shortOfThePlane.Swept = Aabb3d(Vec3d(-0.3f, 0.0f, -1.4f), Vec3d(0.3f, 1.8f, -1.0f));
    const LocalCollisionChoice level = sets.Choose(std::nullopt, shortOfThePlane);
    EXPECT_EQ(level.Source, StaticCollisionSource{});
    EXPECT_FALSE(level.BeyondReach) << "the level's, and nothing beyond reach";
    EXPECT_EQ(sets.Stats().BeyondReach, 0u) << "a choice counts nothing; the caller does";
}

// A shape's reach is judged three ways: the box test a character's choice uses, that choice,
// and the segment test a linked query narrows by the shape's radius. They are one rule.
TEST(LocalCollisionSets, TheBoxTheChoiceAndTheSegmentReachAgreeAtTheBoundary)
{
    DoorWorld fx(Around::OpenFloors);
    // Every length is exact in binary, so the boundary itself is tested; 0.01 m past it is clearly out.
    constexpr float margin = 4.0f;
    fx.Sets.AskReach(kDoor, margin);
    (void)fx.Sets.BuildPending();
    const ApertureFrame& frame = fx.Runtime.Entities().GetResource<ResolvedLinks>().Find(kDoor)->FrameA;
    for (const float radius : { 0.25f, 0.5f })
    {
        const std::array<float, 2> half{ frame.HalfExtents.X, frame.HalfExtents.Y };
        for (int axis = 0; axis < 3; ++axis)
        {
            const float limit = (axis == 0 ? margin : half[axis - 1] + margin) - radius;
            for (const float over : { -0.5f, -0.01f, 0.0f, 0.01f, 0.5f })
                for (const float sign : { 1.0f, -1.0f })
                {
                    const float along = sign * (limit + over);
                    const Vec3d offset = axis == 0 ? frame.Normal * along
                        : axis == 1                  ? frame.Right * along
                                                     : frame.Up * along;
                    const Vec3d centre = frame.Origin + offset;
                    const Aabb3d box = Aabb3d::FromCenterHalfExtent(centre, Vec3d(radius, radius, radius));
                    const bool inside = over <= 0.0f;
                    const std::string what = std::format("axis {} radius {} along {}", axis, radius, along);

                    EXPECT_EQ(BoxWithinApertureReach(frame, box, margin), inside) << what;
                    EXPECT_EQ(SegmentWithinApertureReach(frame, centre, centre, margin - radius).has_value(), inside)
                        << what;
                    const LocalCollisionMotion motion{ .Centre = centre, .Swept = box, .Probed = box };
                    EXPECT_EQ(!fx.Sets.Choose(LocalCollisionKey{ kDoor, DockSide::A }, motion).BeyondReach, inside)
                        << what;
                }
        }
    }
}

TEST(LocalCollisionSets, AReachAskedForBelongsToItsLinkAndOnlyGrows)
{
    DoorWorld fx(Around::OpenFloors);
    fx.AddWindowFacingTheHallDoor(3.0f);
    ASSERT_EQ(fx.Sets.BuildPending().size(), 2u);
    const auto behind = [](float depth) {
        const Aabb3d swept(Vec3d(-0.3f, 0.0f, -0.4f), Vec3d(0.3f, 1.8f, 0.2f));
        return LocalCollisionMotion{ .Centre = Vec3d(0.0f, 0.9f, -0.1f),
                                     .Swept = swept,
                                     .Probed = Aabb3d(swept.Min, Vec3d(0.3f, 1.8f, depth)) };
    };
    ASSERT_TRUE(fx.Sets.Choose(std::nullopt, behind(5.0f)).BeyondReach);

    fx.Sets.AskReach(kDoor, 5.0f);
    const std::span<const LocalCollisionSets::BuildOutcome> built = fx.Sets.BuildPending();
    ASSERT_EQ(built.size(), 1u);
    EXPECT_EQ(built[0].Link, kDoor);
    EXPECT_FALSE(fx.Sets.Choose(std::nullopt, behind(5.0f)).BeyondReach);
    EXPECT_TRUE(fx.Sets.Choose(std::nullopt, behind(5.01f)).BeyondReach);

    fx.Sets.AskReach(kDoor, 4.0f);
    fx.Sets.AskReach(kDoor, 5.0f);
    EXPECT_TRUE(fx.Sets.BuildPending().empty()) << "what it already reaches builds nothing";
    fx.Sets.MarkStale(Everywhere());
    (void)fx.Sets.BuildPending();
    EXPECT_FALSE(fx.Sets.Choose(std::nullopt, behind(5.0f)).BeyondReach) << "kept when the level around it changes";
}

TEST(LocalCollisionSets, AReachThatHoldsTooManyTrianglesIsGivenUpForTheDefault)
{
    DoorWorld fx(Around::OpenFloors);
    std::vector<Vec3d> crowd = Scatter(LocalCollisionSets::MaxTriangles);
    for (Vec3d& vertex : crowd)
        vertex.Z -= LocalCollisionSets::ReachMargin;
    (void)AddMesh(fx, crowd);
    fx.Sets.AskReach(kDoor, 8.0f);
    const std::span<const LocalCollisionSets::BuildOutcome> built = fx.Sets.BuildPending();
    ASSERT_EQ(built.size(), 1u);
    EXPECT_TRUE(built[0].Built) << "the opening still works for everything the default reaches";
    EXPECT_LT(built[0].Triangles, LocalCollisionSets::MaxTriangles);
    EXPECT_EQ(fx.Sets.Stats().ReachGivenUp, 1u);
    EXPECT_EQ(fx.Sets.Stats().OverTriangleCap, 0u);

    fx.Sets.MarkStale(Everywhere());
    (void)fx.Sets.BuildPending();
    EXPECT_EQ(fx.Sets.Stats().ReachGivenUp, 2u);
    ASSERT_EQ(fx.Warnings().size(), 1u) << "counted every build, logged once";
    EXPECT_NE(fx.Warnings()[0].find("8"), std::string::npos) << fx.Warnings()[0];
}

// The boundary: an ask of exactly MaxAskedReach is kept and gathered; a centimetre more is refused
// without a gather, counted and logged once however often it is repeated, and the link keeps ReachMargin.
TEST(LocalCollisionSets, TheAskedReachAtItsMaximum)
{
    constexpr float maximum = LocalCollisionSets::MaxAskedReach;
    const auto behind = [](float depth) {
        const Aabb3d swept(Vec3d(-0.3f, 0.0f, -0.4f), Vec3d(0.3f, 1.8f, 0.2f));
        return LocalCollisionMotion{ .Centre = Vec3d(0.0f, 0.9f, -0.1f),
                                     .Swept = swept,
                                     .Probed = Aabb3d(swept.Min, Vec3d(0.3f, 1.8f, depth)) };
    };
    {
        DoorWorld fx(Around::OpenFloors);
        (void)fx.Sets.BuildPending();
        fx.Sets.AskReach(kDoor, maximum);
        EXPECT_EQ(fx.Sets.BuildPending().size(), 1u);
        EXPECT_EQ(fx.Sets.Stats().AskedGathers, 1u);
        EXPECT_EQ(fx.Sets.Stats().ReachPastMaximum, 0u);
        EXPECT_FALSE(fx.Sets.Choose(std::nullopt, behind(maximum)).BeyondReach);
        EXPECT_TRUE(fx.Warnings().empty());
    }
    {
        DoorWorld fx(Around::OpenFloors);
        (void)fx.Sets.BuildPending();
        for (const float asked : { maximum + 0.01f, 20.0f, 1.0e6f, maximum + 0.01f })
            fx.Sets.AskReach(kDoor, asked);
        EXPECT_TRUE(fx.Sets.BuildPending().empty()) << "nothing is built for an ask that was refused";
        EXPECT_EQ(fx.Sets.Stats().AskedGathers, 0u);
        EXPECT_EQ(fx.Sets.Stats().ReachPastMaximum, 1u) << "once for the link, however often it is asked";
        ASSERT_EQ(fx.Warnings().size(), 1u);
        EXPECT_NE(fx.Warnings()[0].find("more than the 8.0 m"), std::string::npos) << fx.Warnings()[0];
        EXPECT_TRUE(fx.Sets.Choose(std::nullopt, behind(LocalCollisionSets::ReachMargin + 0.01f)).BeyondReach);

        fx.Sets.AskReach(kDoor, 4.0f);
        EXPECT_EQ(fx.Sets.BuildPending().size(), 1u) << "an ask within the maximum is still kept";
        EXPECT_FALSE(fx.Sets.Choose(std::nullopt, behind(4.0f)).BeyondReach);
    }
}

// More triangles stand in the asked reach than a set holds: the ask is given up once, and what is
// asked of the link afterwards, or changes outside the asked reach, does not gather there again.
TEST(LocalCollisionSets, AReachGivenUpIsNotGatheredAgainUntilItsGeometryChanges)
{
    DoorWorld fx(Around::OpenFloors);
    std::vector<Vec3d> crowd = Scatter(LocalCollisionSets::MaxTriangles);
    for (Vec3d& vertex : crowd)
        vertex.Z -= LocalCollisionSets::ReachMargin + 0.5f;
    const PhysicsBodyId body = AddMesh(fx, crowd);
    fx.Sets.AskReach(kDoor, 6.0f);
    ASSERT_EQ(fx.Sets.BuildPending().size(), 1u);
    ASSERT_EQ(fx.Sets.Stats().AskedGathers, 1u);
    ASSERT_EQ(fx.Sets.Stats().ReachGivenUp, 1u);

    for (const float larger : { 6.5f, 7.0f, LocalCollisionSets::MaxAskedReach })
    {
        fx.Sets.AskReach(kDoor, larger);
        EXPECT_TRUE(fx.Sets.BuildPending().empty()) << "asked " << larger;
    }
    fx.Sets.MarkStale(Aabb3d(Vec3d(100.0f, 0.0f, 100.0f), Vec3d(101.0f, 1.0f, 101.0f)));
    EXPECT_TRUE(fx.Sets.BuildPending().empty());
    EXPECT_EQ(fx.Sets.Stats().AskedGathers, 1u) << "no large gather was repeated";

    fx.Sets.MarkStale(Aabb3d(Vec3d(0.0f, 0.0f, -5.0f), Vec3d(0.1f, 0.1f, -4.9f)));
    EXPECT_EQ(fx.Sets.BuildPending().size(), 1u) << "a change inside the asked reach, though past the kept one";
    EXPECT_EQ(fx.Sets.Stats().AskedGathers, 2u);
    EXPECT_EQ(fx.Sets.Stats().ReachGivenUp, 2u);

    fx.Physics.RemoveBody(body);
    EXPECT_EQ(fx.Sets.BuildPending().size(), 1u);
    EXPECT_EQ(fx.Sets.Stats().AskedGathers, 3u);
    EXPECT_EQ(fx.Sets.Stats().ReachGivenUp, 2u) << "it holds now";
    EXPECT_EQ(fx.Warnings().size(), 1u) << "logged once for the link";
}

// The sets are rebuilt on every residency change; a body asleep beside the
// aperture must not be woken by the old sets going.
TEST(LocalCollisionSets, ARebuildLeavesASleepingBodyBesideTheApertureAsleep)
{
    DoorWorld fx(Around::OpenFloors);
    BodyDesc crate;
    crate.Shape = CollisionShape::MakeBox(Vec3d(0.25f, 0.25f, 0.25f));
    crate.Position = Vec3d(0.0f, 0.25f, -1.0f);
    crate.Motion = BodyMotion::Dynamic;
    const PhysicsBodyId body = fx.Physics.AddBody(crate);
    ASSERT_TRUE(body.IsValid());
    (void)fx.Sets.BuildPending();
    for (int tick = 0; tick < 600 && fx.Physics.IsBodyActive(body); ++tick)
        fx.Physics.Step(kDt);
    ASSERT_FALSE(fx.Physics.IsBodyActive(body)) << "settled and asleep";

    fx.Sets.MarkStale(Everywhere());
    const std::span<const LocalCollisionSets::BuildOutcome> rebuilt = fx.Sets.BuildPending();
    ASSERT_EQ(rebuilt.size(), 1u);
    ASSERT_TRUE(rebuilt.front().Built);
    EXPECT_FALSE(fx.Physics.IsBodyActive(body));
}

namespace
{
    PhysicsWorldConfig BodiesOf(std::uint32_t count)
    {
        PhysicsWorldConfig config;
        config.MaxBodies = count;
        return config;
    }

    BodyDesc Crate(const Vec3d& at)
    {
        BodyDesc crate;
        crate.Shape = CollisionShape::MakeBox(Vec3d(0.25f, 0.25f, 0.25f));
        crate.Position = at;
        crate.Motion = BodyMotion::Dynamic;
        return crate;
    }
}

// The bound on sets is the body pool they share with gameplay: two floors, so
// three bodies hold one set and refuse the other.
TEST(LocalCollisionSets, ARefusedBodyRefusesTheLinkByNameAndCountsIt)
{
    DoorWorld fx(Around::OpenFloors, BodiesOf(3));
    ASSERT_EQ(fx.Physics.BodyCount(), 2u);
    const std::span<const LocalCollisionSets::BuildOutcome> built = fx.Sets.BuildPending();
    ASSERT_EQ(built.size(), 1u);
    EXPECT_FALSE(built.front().Built);

    EXPECT_EQ(fx.Sets.Stats().BuildFailures, 1u);
    EXPECT_EQ(fx.Sets.Stats().Builds, 1u);
    EXPECT_EQ(fx.Sets.Stats().Alive, 0u);
    EXPECT_FALSE(fx.Sets.Find({ kDoor, DockSide::A })) << "the set that was made is dropped with its link";
    EXPECT_FALSE(fx.Sets.Find({ kDoor, DockSide::B }));
    EXPECT_EQ(fx.Physics.BodyCount(), 2u) << "and gives its body back";
    EXPECT_EQ(fx.Physics.GetCapacityFailures().BodiesRefused, 1u) << "the pool reports it too";
    ASSERT_EQ(fx.Lines.Errors().size(), 1u);
    EXPECT_NE(fx.Lines.Errors()[0].find("MaxBodies"), std::string::npos) << fx.Lines.Errors()[0];
    EXPECT_NE(fx.Lines.Errors()[0].find(LinkIdToString(kDoor)), std::string::npos) << "named: " << fx.Lines.Errors()[0];

    fx.Movers.RecordSweeps(true);
    const EntityId walker = fx.Character(Vec3d{ 0, 1.0f, -2 }, PersistentStoragePartition);
    fx.WalkForward(walker, 120);
    EXPECT_EQ(RelocationSerialOf(fx.Runtime.Entities(), walker), 0u);
    const LinkTraversalStats& stats = EnsureLinkCrossings(fx.Runtime.Entities()).Stats;
    EXPECT_GT(stats.Refusals[static_cast<std::size_t>(CrossingRefusal::NoLocalCollision)], 0u);
}

// With room for both, a set holds nothing a gameplay body could not hold: the
// body past the last one is refused and counted as any body would be, and a
// rebuild at a full pool needs only the bodies its old sets just gave back.
TEST(LocalCollisionSets, ARebuildAtAFullPoolIsNotRefusedForItsOwnOldSets)
{
    DoorWorld fx(Around::OpenFloors, BodiesOf(4));
    (void)fx.Sets.BuildPending();
    ASSERT_TRUE(fx.Sets.Find({ kDoor, DockSide::B }));
    ASSERT_EQ(fx.Physics.BodyCount(), 4u);

    EXPECT_FALSE(fx.Physics.AddBody(Crate(Vec3d(0.0f, 5.0f, -1.0f))).IsValid()) << "gameplay is refused at the cap";
    EXPECT_EQ(fx.Physics.GetCapacityFailures().BodiesRefused, 1u);

    fx.Sets.MarkStale(Everywhere());
    const std::span<const LocalCollisionSets::BuildOutcome> rebuilt = fx.Sets.BuildPending();
    ASSERT_EQ(rebuilt.size(), 1u);
    EXPECT_TRUE(rebuilt.front().Built);
    EXPECT_EQ(fx.Sets.Stats().BuildFailures, 0u);
    EXPECT_EQ(fx.Physics.BodyCount(), 4u);
}

// Static collision that changes inside one link's reach rebuilds that link and
// nothing else, wherever in the world it is made or from whichever zone.
TEST(LocalCollisionSets, OnlyTheLinksWhoseReachMeetsAStaticChangeAreBuiltAgain)
{
    DoorWorld fx(Around::OpenFloors);
    fx.AddWindowFacingTheHallDoor(10.0f);
    (void)fx.Sets.BuildPending();
    ASSERT_EQ(fx.Sets.Stats().LinksBuilt, 2u);
    ASSERT_TRUE(fx.Sets.Find({ kWindow, DockSide::A }));

    EXPECT_TRUE(fx.Sets.BuildPending().empty());
    EXPECT_EQ(fx.Sets.Stats().Builds, 2u) << "nothing changed";

    (void)AddStaticBox(fx.Physics, Vec3d(1.0f, 1.0f, 1.0f), Vec3d(500.0f, 0.0f, 500.0f));
    EXPECT_TRUE(fx.Sets.BuildPending().empty());
    EXPECT_EQ(fx.Sets.Stats().Builds, 2u) << "a static body far from every aperture";

    const PhysicsBodyId near = AddStaticBox(fx.Physics, Vec3d(0.5f, 0.5f, 0.5f), Vec3d(2.0f, 0.5f, -2.0f));
    const std::span<const LocalCollisionSets::BuildOutcome> beside = fx.Sets.BuildPending();
    ASSERT_EQ(beside.size(), 1u);
    EXPECT_EQ(beside.front().Link, kDoor) << "a body inside the room door's reach, from no zone of the link";
    EXPECT_EQ(fx.Sets.Stats().Builds, 3u);

    fx.Physics.RemoveBody(near);
    const std::span<const LocalCollisionSets::BuildOutcome> gone = fx.Sets.BuildPending();
    ASSERT_EQ(gone.size(), 1u);
    EXPECT_EQ(gone.front().Link, kDoor) << "and the same when it goes";
}

// Sets built from a stale link's replacement are not made until its build: the
// old ones serve until then.
TEST(LocalCollisionSets, AStaleLinksOldSetsServeUntilItsBuild)
{
    DoorWorld fx(Around::OpenFloors);
    (void)fx.Sets.BuildPending();
    const StaticCollisionSource before = *fx.Sets.Find({ kDoor, DockSide::A });

    (void)AddStaticBox(fx.Physics, Vec3d(0.5f, 0.5f, 0.5f), Vec3d(2.0f, 0.5f, -2.0f));
    EXPECT_EQ(fx.Sets.Find({ kDoor, DockSide::A }), before) << "marked by the change, not yet built";
    (void)fx.Sets.BuildPending();
    const std::optional<StaticCollisionSource> after = fx.Sets.Find({ kDoor, DockSide::A });
    ASSERT_TRUE(after.has_value());
    EXPECT_NE(*after, before);
}

// A transition the link resolution made between two reconciles is not needed
// to remove a set.
TEST(LocalCollisionSets, ASetIsRemovedByDifferenceWhenItsTransitionWasMissed)
{
    DoorWorld fx(Around::OpenFloors);
    (void)fx.Sets.BuildPending();
    ASSERT_TRUE(fx.Sets.Holds(kDoor));

    ASSERT_TRUE(fx.Runtime.RequestDetach(kHall));
    fx.Runtime.FlushLifecycleRequests();
    (void)fx.Runtime.BeginResidencyProcessing();
    fx.Runtime.FinalizeResidencyProcessing();
    ResolvedLinks& links = fx.Runtime.Entities().GetResource<ResolvedLinks>();
    links.Update(fx.Runtime);
    EXPECT_FALSE(links.Transitions().empty());
    links.Update(fx.Runtime);
    EXPECT_TRUE(links.Transitions().empty()) << "the frame that saw it has passed";
    EXPECT_TRUE(fx.Sets.Holds(kDoor));

    fx.Traversal.ReconcileLocalCollision();
    EXPECT_FALSE(fx.Sets.Holds(kDoor));
    EXPECT_EQ(fx.Sets.Stats().Alive, 0u);
    EXPECT_EQ(fx.Physics.BodyCount(), 2u) << "only the level's floors";
}

// An aperture set into its wall by more than the cut leaves the wall's face
// across the opening; flush on the wall's face it does not.
TEST(LocalCollisionSets, AnApertureEmbeddedInItsWallIsReportedOncePerLink)
{
    {
        DoorWorld flush(Around::FlushWalls);
        (void)flush.Sets.BuildPending();
        EXPECT_EQ(flush.Sets.Stats().EmbeddedApertures, 0u);
        EXPECT_TRUE(flush.Warnings().empty());
    }
    DoorWorld fx(Around::EmbeddedWall);
    (void)fx.Sets.BuildPending();
    EXPECT_EQ(fx.Sets.Stats().EmbeddedApertures, 1u);
    ASSERT_EQ(fx.Warnings().size(), 1u);
    EXPECT_NE(fx.Warnings()[0].find("sheet across the opening"), std::string::npos) << fx.Warnings()[0];
    EXPECT_NE(fx.Warnings()[0].find(LinkIdToString(kDoor)), std::string::npos);
    EXPECT_NE(fx.Warnings()[0].find("aperture A"), std::string::npos);

    fx.Sets.MarkStale(Everywhere());
    (void)fx.Sets.BuildPending();
    EXPECT_EQ(fx.Sets.Stats().EmbeddedApertures, 2u) << "counted at every build";
    EXPECT_EQ(fx.Warnings().size(), 1u) << "logged once";
    EXPECT_TRUE(fx.Sets.Find({ kDoor, DockSide::A })) << "the link is still built";
}

TEST(LocalCollisionSets, TheEmbeddedDepthAtItsBoundaries)
{
    ApertureFrame frame;
    frame.Origin = Vec3d::Zero();
    frame.Normal = Vec3d(0.0f, 0.0f, 1.0f);
    frame.Right = Vec3d(1.0f, 0.0f, 0.0f);
    frame.Up = Vec3d(0.0f, 1.0f, 0.0f);
    frame.HalfExtents = Vec2d{ 1.0f, 2.0f };
    const auto sheetAt = [](float depth, float shift = 0.0f) {
        return std::vector<Vec3d>{ Vec3d(-3.0f + shift, -3.0f, depth), Vec3d(3.0f + shift, -3.0f, depth),
                                   Vec3d(0.0f + shift, 3.0f, depth) };
    };
    constexpr float cut = ApertureTolerance::CollisionCut;
    constexpr float deepest = ApertureTolerance::EmbeddedDepth;

    EXPECT_FALSE(ApertureEmbeddedInSurface(sheetAt(cut), frame)) << "the cut removes what is not past it";
    EXPECT_TRUE(ApertureEmbeddedInSurface(sheetAt(cut + 0.001f), frame));
    EXPECT_TRUE(ApertureEmbeddedInSurface(sheetAt(deepest), frame));
    EXPECT_FALSE(ApertureEmbeddedInSurface(sheetAt(deepest + 0.001f), frame)) << "a wall further off is a wall";
    EXPECT_FALSE(ApertureEmbeddedInSurface(sheetAt(-0.1f), frame)) << "behind the plane";
    EXPECT_FALSE(ApertureEmbeddedInSurface(sheetAt(0.1f, 10.0f), frame)) << "not across the centre";
    EXPECT_FALSE(ApertureEmbeddedInSurface({}, frame));
}

// A side with nothing to hold is a side the character meets nothing on, not a
// link that could not be made: open space, and a graze that clips to slivers.
TEST(LocalCollisionSets, ASideWithNothingSolidIsBuiltAsAnEmptyOne)
{
    DoorWorld open(Around::Open);
    const std::span<const LocalCollisionSets::BuildOutcome> built = open.Sets.BuildPending();
    ASSERT_EQ(built.size(), 1u);
    EXPECT_TRUE(built.front().Built);
    EXPECT_TRUE(open.Sets.Find({ kDoor, DockSide::A }));
    EXPECT_TRUE(open.Sets.Find({ kDoor, DockSide::B }));

    DoorWorld grazed(Around::Open);
    // Pokes half a millimetre into the room door's reach by a corner: every piece clipped to it is a sliver.
    (void)AddStaticBox(grazed.Physics, Vec3d(1.0f, 1.0f, 1.0f), Vec3d(4.4995f, 6.4995f, 3.4995f));
    const std::span<const LocalCollisionSets::BuildOutcome> slivers = grazed.Sets.BuildPending();
    ASSERT_EQ(slivers.size(), 1u);
    EXPECT_GT(slivers.front().Triangles, 0u) << "the clip left triangles, and none is solid";
    EXPECT_TRUE(slivers.front().Built);
    EXPECT_EQ(grazed.Sets.Stats().BuildFailures, 0u);
    EXPECT_TRUE(grazed.Sets.Find({ kDoor, DockSide::A }));
    EXPECT_TRUE(grazed.Lines.Errors().empty());
}

// The two sets of a link agree in front of each plane and through the opening,
// not behind a plane. A capsule beside the rim crosses on the room's set and
// is placed on the hall's: its position, taken back through the mapping, moves
// no more than a tick's travel across the commit, and it is supported on the
// same floor on every tick but the commit's own, where the relocation forgets
// support (`ForgetSupport`, MovementRelocation.cpp) and the next sweep finds the floor.
TEST(LocalCollisionSets, TheCommitOfACapsuleOnTheRimKeepsItsSupportAndPosition)
{
    DoorWorld fx(Around::FlushWalls);
    fx.Movers.RecordSweeps(true);
    const ResolvedLink& link = *fx.Runtime.Entities().GetResource<ResolvedLinks>().Find(kDoor);
    const float rimCentre = link.FrameA.HalfExtents.X - CharacterController{}.Radius - 2.0f * ApertureTolerance::CapsuleFit;
    const EntityId walker = fx.Character(Vec3d{ rimCentre, 0.95f, -2.0f }, PersistentStoragePartition);
    for (int tick = 0; tick < 20; ++tick)
        fx.Tick(walker, Vec3d(0.0f, -2.0f, 0.0f));
    ASSERT_EQ(fx.Runtime.Entities().TryGet<SupportState>(walker)->Kind, SupportKind::Stable);

    const Vec3d push(0.0f, -2.0f, 3.0f);
    const float oneTick = push.Z * kDt;
    const auto inTheRoom = [&] {
        const Vec3d at = fx.Centre(walker);
        return RelocationSerialOf(fx.Runtime.Entities(), walker) % 2 == 0 ? at : link.BToA.TransformPoint(at);
    };
    Vec3d previous = inTheRoom();
    float largestStep = 0.0f;
    float widestDrift = 0.0f;
    int commitTick = -1;
    int unstable = 0;
    for (int tick = 0; tick < 240 && (commitTick < 0 || tick < commitTick + 30); ++tick)
    {
        fx.Tick(walker, fx.Carried(walker, push));
        if (commitTick < 0 && RelocationSerialOf(fx.Runtime.Entities(), walker) == 1)
            commitTick = tick;
        const Vec3d now = inTheRoom();
        largestStep = std::max(largestStep, (now - previous).Magnitude());
        widestDrift = std::max(widestDrift, std::abs(now.Y - previous.Y));
        if (tick != commitTick && fx.Runtime.Entities().TryGet<SupportState>(walker)->Kind != SupportKind::Stable)
            ++unstable;
        previous = now;
    }

    ASSERT_GE(commitTick, 0) << "the capsule on the rim crossed";
    EXPECT_LE(largestStep, oneTick + 0.02f) << "no jump beyond one tick's motion, at the commit or off it";
    EXPECT_LT(widestDrift, 0.02f) << "the floor behind the plane is the floor in front of the exit";
    EXPECT_EQ(unstable, 0) << "support stayed stable on every tick before and after the commit";
    EXPECT_EQ(fx.Runtime.Entities().TryGet<SupportState>(walker)->Kind, SupportKind::Stable);
}

// A hit on a set names the body it copies, so a character standing on one stands
// on the floor itself.
TEST(LocalCollisionSets, ACharacterOnASetStandsOnTheFloorItCopies)
{
    const EntityId floor{ 56, 1 };
    DoorWorld fx(Around::Open);
    (void)AddStaticBox(fx.Physics, Vec3d(4.0f, 2.5f, 0.1f), Vec3d(0.0f, 1.5f, 0.1f), EntityId{ 55, 1 });
    (void)AddStaticBox(fx.Physics, Vec3d(4.0f, 0.5f, 4.0f), Vec3d(0.0f, -0.5f, -4.0f), floor);
    const EntityId walker = fx.Character(Vec3d{ 0.0f, 0.95f, -0.2f }, PersistentStoragePartition);
    for (int tick = 0; tick < 20; ++tick)
        fx.Tick(walker, Vec3d(0.0f, -2.0f, 0.0f));
    ASSERT_TRUE(fx.Sets.Find({ kDoor, DockSide::A }));
    const SupportState* support = std::as_const(fx.Runtime.Entities()).TryGet<SupportState>(walker);
    ASSERT_NE(support, nullptr);
    ASSERT_EQ(support->Kind, SupportKind::Stable);
    EXPECT_EQ(support->Surface, floor);
}

// A query that names a set strikes the entities it copies and passes over the ones it ignores.
TEST(LocalCollisionSets, AQueryOnASetStrikesAndIgnoresTheEntitiesItCopies)
{
    const EntityId floor{ 56, 1 };
    DoorWorld fx(Around::Open);
    (void)AddStaticBox(fx.Physics, Vec3d(4.0f, 0.5f, 4.0f), Vec3d(0.0f, -0.5f, -4.0f), floor);
    (void)fx.Sets.BuildPending();
    const std::optional<StaticCollisionSource> set = fx.Sets.Find({ kDoor, DockSide::A });
    ASSERT_TRUE(set);
    const PhysicsQueries queries(fx.Physics);
    const Vec3d above(0.0f, 1.0f, -1.0f);

    const RaycastHit struck = queries.Raycast(above, Vec3d(0.0f, -1.0f, 0.0f), 3.0f, { .StaticCollision = *set });
    ASSERT_TRUE(struck.Hit);
    EXPECT_EQ(struck.Entity, floor);
    EXPECT_FALSE(struck.Carried);
    const ShapeSweepHit swept = queries.SweepShape(CollisionShape::MakeSphere(0.2f), above, Quatf::Identity(),
                                                   Vec3d(0.0f, -1.0f, 0.0f), 3.0f, { .StaticCollision = *set });
    ASSERT_TRUE(swept.Hit);
    EXPECT_EQ(swept.Entity, floor);

    const PhysicsQueryFilter ignoring{ .IgnoreEntities = std::span(&floor, 1), .StaticCollision = *set };
    EXPECT_FALSE(queries.Raycast(above, Vec3d(0.0f, -1.0f, 0.0f), 3.0f, ignoring).Hit);
    EXPECT_FALSE(queries.SweepShape(CollisionShape::MakeSphere(0.2f), above, Quatf::Identity(),
                                    Vec3d(0.0f, -1.0f, 0.0f), 3.0f, ignoring)
                     .Hit);
    std::vector<EntityId> overlapping;
    queries.OverlapShape(CollisionShape::MakeSphere(0.2f), Vec3d(0.0f, 0.1f, -1.0f), Quatf::Identity(), overlapping,
                         { .StaticCollision = *set });
    EXPECT_EQ(overlapping, std::vector<EntityId>{ floor });
    queries.OverlapShape(CollisionShape::MakeSphere(0.2f), Vec3d(0.0f, 0.1f, -1.0f), Quatf::Identity(), overlapping,
                         ignoring);
    EXPECT_TRUE(overlapping.empty());
}

// What a set at the triangle cap holds in the backend, with and without the number each triangle
// carries for its source, and what the source table adds beside it.
void RecordMeshMemory(Bench::Recorder& recorder)
{
    const std::vector<Vec3d> triangles = Scatter(LocalCollisionSets::MaxTriangles);
    CollisionShapeCache cache;
    const CollisionShapeCache::MeshBuild numbered = cache.BuildMesh(triangles);
    ASSERT_EQ(numbered.Status, CollisionShapeCache::MeshBuildStatus::Built);
    recorder.Record("mesh_at_cap.triangles", "count", static_cast<double>(triangles.size() / 3));
    recorder.Record("mesh_at_cap.numbered_bytes", "bytes", static_cast<double>(cache.SizeBytes(numbered.Shape)));
    recorder.Record("mesh_at_cap.triangle_source_bytes", "bytes", static_cast<double>(sizeof(TriangleSource)));
    recorder.Record("mesh_at_cap.source_table_bytes", "bytes",
                    static_cast<double>(sizeof(TriangleSource) * (triangles.size() / 3)));
#ifdef SENCHA_ENABLE_COOK
    std::vector<std::uint32_t> indices(triangles.size());
    for (std::size_t corner = 0; corner < indices.size(); ++corner)
        indices[corner] = static_cast<std::uint32_t>(corner);
    const CollisionShapeHandle plain = cache.LoadBlob(BakeCollisionBlob(triangles, indices));
    ASSERT_TRUE(plain.IsValid());
    recorder.Record("mesh_at_cap.unnumbered_bytes", "bytes", static_cast<double>(cache.SizeBytes(plain)));
#endif
}

// Times the build the doc's cost table quotes (docs/physics/local-collision.md,
// "Cost"). Skipped unless SENCHA_LOCAL_COLLISION_BENCH_OUT names the JSON to
// write; the numbers mean something only from an optimized build:
//   cmake --build build-profile --target physics_tests
//   SENCHA_LOCAL_COLLISION_BENCH_OUT=/tmp/local_collision.json
//   build-profile/test/physics_tests --gtest_filter=LocalCollisionBench.Generate
TEST(LocalCollisionBench, Generate)
{
    const char* out = std::getenv("SENCHA_LOCAL_COLLISION_BENCH_OUT");
    if (out == nullptr)
        GTEST_SKIP() << "set SENCHA_LOCAL_COLLISION_BENCH_OUT to record the local collision build bench";
    Bench::Recorder recorder;
    const int reps = Bench::RepsFromEnvironment("SENCHA_LOCAL_COLLISION_BENCH_REPS", 12);

    DoorWorld bare(Around::OpenFloors);
    const std::size_t without = BuiltTriangles(bare);
    const std::size_t room = LocalCollisionSets::MaxTriangles - without;
    for (const std::size_t scattered : { std::size_t{ 0 }, std::size_t{ 300 }, room })
    {
        DoorWorld fx(Around::OpenFloors);
        if (scattered > 0)
            (void)AddMesh(fx, Scatter(scattered));
        std::vector<double> milliseconds;
        std::size_t triangles = 0;
        for (int rep = 0; rep < reps; ++rep)
        {
            fx.Sets.MarkStale(Everywhere());
            const auto start = Bench::Clock::now();
            const std::span<const LocalCollisionSets::BuildOutcome> built = fx.Sets.BuildPending();
            milliseconds.push_back(Bench::MillisecondsSince(start));
            ASSERT_EQ(built.size(), 1u);
            ASSERT_TRUE(built.front().Built) << "a benchmark that dropped work is a failed run";
            triangles = built.front().Triangles;
        }
        const std::string name = std::format("one_link.{}_scattered", scattered);
        recorder.Record(name + ".triangles", "count", static_cast<double>(triangles));
        recorder.Record(name + ".build_median", "ms", Bench::Median(milliseconds));
        recorder.Record(name + ".build_max", "ms", *std::ranges::max_element(milliseconds));
    }
    RecordMeshMemory(recorder);
    const std::filesystem::path json(out);
    EXPECT_TRUE(recorder.WriteJson(json));
    EXPECT_TRUE(recorder.WriteCsv(std::filesystem::path(json).replace_extension(".csv")));
}
