// The local collision sets at a link's apertures: what each holds, when they
// exist, and their limits (docs/physics/local-collision.md).

#include "LinkCrossingHost.h"

#include <movement/LinkTraversal.h>
#include <physics/PhysicsQueries.h>
#include <world/relocation/RelocationSerial.h>

#include <gtest/gtest.h>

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
        desc.MeshShape = fx.Shapes.BuildMesh(triangles);
        desc.Motion = BodyMotion::Static;
        desc.Layer = CollisionLayer::Static;
        return fx.Physics.AddBody(desc);
    }

    std::size_t BuiltTriangles(DoorWorld& fx)
    {
        fx.Sets.MarkStale();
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
        fx.Movers.Drive(fx.Runtime.Entities(), fx.Partitions, kDt, kGravity);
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
        EXPECT_TRUE(fx.Lines.Errors.empty());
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
        ASSERT_EQ(fx.Lines.Errors.size(), 1u) << "logged once";
        EXPECT_NE(fx.Lines.Errors[0].find("solid wall"), std::string::npos) << fx.Lines.Errors[0];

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

    EXPECT_EQ(fx.Sets.Choose(std::nullopt, probing(margin)), room);
    EXPECT_EQ(fx.Sets.Stats().BeyondReach, 0u);
    EXPECT_EQ(fx.Sets.Choose(std::nullopt, probing(margin + 0.01f)), StaticCollisionSource{});
    EXPECT_EQ(fx.Sets.Stats().BeyondReach, 1u);
    EXPECT_EQ(fx.Sets.Choose(LocalCollisionKey{ kDoor, DockSide::A }, probing(margin + 0.01f)),
              StaticCollisionSource{});
    EXPECT_EQ(fx.Sets.Stats().BeyondReach, 2u);

    LocalCollisionMotion shortOfThePlane = probing(margin + 0.01f);
    shortOfThePlane.Swept = Aabb3d(Vec3d(-0.3f, 0.0f, -1.4f), Vec3d(0.3f, 1.8f, -1.0f));
    EXPECT_EQ(fx.Sets.Choose(std::nullopt, shortOfThePlane), StaticCollisionSource{});
    EXPECT_EQ(fx.Sets.Stats().BeyondReach, 2u) << "the level's, and nothing beyond reach";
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

    fx.Sets.MarkStale();
    const std::span<const LocalCollisionSets::BuildOutcome> rebuilt = fx.Sets.BuildPending();
    ASSERT_EQ(rebuilt.size(), 1u);
    ASSERT_TRUE(rebuilt.front().Built);
    EXPECT_FALSE(fx.Physics.IsBodyActive(body));
}
