// Linked queries at apertures set flat on a wall: each leg meets the local collision
// set of the aperture it is at, within that set's reach, and the level's beyond it.
// A hit on a set reports the entity and the space of the geometry it copies.

#include "LinkCrossingHost.h"

#include <physics/LinkedPhysicsQueries.h>
#include <physics/PhysicsAuthoredQueries.h>
#include <physics/PhysicsQueries.h>

#include <gtest/gtest.h>

#include <cmath>
#include <span>

using namespace LinkCrossingTest;

namespace
{
    const EntityId kRoomWall{ 51, 1 };
    const EntityId kHallWall{ 52, 1 };
    const EntityId kHallFacing{ 53, 1 };
    const EntityId kHallFar{ 54, 1 };
    const EntityId kRoomPillar{ 55, 1 };
    const EntityId kHallStep{ 57, 1 };

    const Vec3d kIntoTheRoomDoor(0.0f, 0.0f, 1.0f);
    const PhysicsQueryFilter kEverything{};

    void Box(PhysicsWorld& physics, EntityId entity, const Vec3d& centre, const Vec3d& half)
    {
        ASSERT_TRUE(AddStaticBox(physics, half, centre, entity).IsValid());
    }

    PhysicsWorldConfig BodiesOf(std::uint32_t count)
    {
        PhysicsWorldConfig config;
        config.MaxBodies = count;
        return config;
    }

    enum class Walls : std::uint8_t
    {
        // Each door set flat on its wall.
        Flush,
        // Each door's wall 2.5 m behind it.
        Recessed,
    };

    // DoorWorld's doors (the room's faces -Z at the origin, spanning x -1..1 and
    // y -1..3; the hall's faces -X at x = 40) in walls of their own. In the hall,
    // a wall 1.5 m in front of its door, within the set's reach, covers y 1.5..3;
    // past the reach, a wall 9.5 m in front covers it all.
    struct DoorWalls : DoorWorld
    {
        explicit DoorWalls(Walls walls, const PhysicsWorldConfig& config = {})
            : DoorWorld(Around::Open, config)
        {
            const float behind = walls == Walls::Flush ? 0.0f : 2.5f;
            Box(Physics, kRoomWall, Vec3d(0.0f, 1.0f, behind + 0.25f), Vec3d(6.0f, 4.0f, 0.25f));
            Box(Physics, kHallWall, Vec3d(40.25f + behind, 1.0f, 0.0f), Vec3d(0.25f, 4.0f, 6.0f));
            Box(Physics, kHallFacing, Vec3d(38.25f, 2.25f, 0.0f), Vec3d(0.25f, 0.75f, 2.0f));
            Box(Physics, kHallFar, Vec3d(30.25f, 1.0f, 0.0f), Vec3d(0.25f, 4.0f, 6.0f));
        }

        // What a frame does before anything queries: the sets of the links held are built.
        void Build() { (void)Sets.BuildPending(); }

        std::span<const ResolvedLink> Links() const
        {
            return ActiveLinksOf(Runtime.Entities());
        }

        LinkedRaycastHit Ray(const Vec3d& origin, float length = 40.0f) const
        {
            return RaycastThroughLinks(PhysicsQueries(Physics), Links(), &Sets, origin, kIntoTheRoomDoor, length,
                                       kEverything);
        }

        LinkedSweepHit Sweep(float radius, const Vec3d& origin, float length = 40.0f) const
        {
            return SweepShapeThroughLinks(PhysicsQueries(Physics), Links(), &Sets, CollisionShape::MakeSphere(radius),
                                          origin, Quatf::Identity(), kIntoTheRoomDoor, length, kEverything);
        }
    };
}

TEST(LinkedQueriesAtLocalCollision, ARayIntoAFlushWallsApertureStrikesTheFarSidesWallAsItself)
{
    DoorWalls fx(Walls::Flush);
    fx.Build();
    const LinkedRaycastHit traced = fx.Ray(Vec3d(0.0f, 2.0f, -5.0f));
    ASSERT_TRUE(traced.Hit.Hit);
    EXPECT_EQ(traced.Hit.Entity, kHallFacing) << "the wall the exit's set copies, not the set and not the room's wall";
    ASSERT_TRUE(traced.Through.has_value());
    EXPECT_EQ(traced.Through->Id, kDoor);
    EXPECT_NEAR(traced.Hit.Point.X, 38.5f, 1e-3f) << "a point in the hall";
    EXPECT_NEAR(traced.Hit.Point.Z, 0.0f, 1e-3f);
    EXPECT_NEAR(traced.Hit.Normal.X, 1.0f, 1e-3f);
    EXPECT_NEAR(traced.Hit.Distance, 5.0f + 1.5f, 1e-3f);
    EXPECT_FALSE(traced.Hit.Carried);
}

TEST(LinkedQueriesAtLocalCollision, AFarLegLeavesTheExitsReachForTheLevelsGeometry)
{
    DoorWalls fx(Walls::Flush);
    fx.Build();
    const LinkedRaycastHit traced = fx.Ray(Vec3d(0.0f, 1.0f, -5.0f));
    ASSERT_TRUE(traced.Hit.Hit);
    EXPECT_EQ(traced.Hit.Entity, kHallFar) << "a wall past the exit's reach, which its set does not hold";
    ASSERT_TRUE(traced.Through.has_value());
    EXPECT_NEAR(traced.Hit.Distance, 5.0f + 9.5f, 1e-3f);
}

TEST(LinkedQueriesAtLocalCollision, ALongRayMeetsTheLevelBeforeTheEntrysReach)
{
    DoorWalls fx(Walls::Flush);
    Box(fx.Physics, kRoomPillar, Vec3d(0.0f, 1.0f, -30.0f), Vec3d(0.3f, 3.0f, 0.5f));
    fx.Build();

    const LinkedRaycastHit beside = fx.Ray(Vec3d(0.8f, 1.0f, -60.0f), 80.0f);
    ASSERT_TRUE(beside.Hit.Hit);
    EXPECT_EQ(beside.Hit.Entity, kHallFar) << "from 60 m out it still passes the door";
    EXPECT_TRUE(beside.Through.has_value());

    const LinkedRaycastHit blocked = fx.Ray(Vec3d(0.0f, 1.0f, -60.0f), 80.0f);
    ASSERT_TRUE(blocked.Hit.Hit);
    EXPECT_EQ(blocked.Hit.Entity, kRoomPillar) << "a pillar 30 m before the door, far outside the entry set's reach";
    EXPECT_NEAR(blocked.Hit.Distance, 29.5f, 1e-3f);
    EXPECT_FALSE(blocked.Through.has_value());
}

TEST(LinkedQueriesAtLocalCollision, ASphereDeadCentrePassesAndOneOnTheRimStrikesTheRim)
{
    DoorWalls fx(Walls::Flush);
    fx.Build();
    const LinkedSweepHit centre = fx.Sweep(0.1f, Vec3d(0.0f, 2.0f, -5.0f));
    ASSERT_TRUE(centre.Hit.Hit);
    EXPECT_EQ(centre.Hit.Entity, kHallFacing);
    ASSERT_TRUE(centre.Through.has_value());
    EXPECT_NEAR(centre.Hit.Fraction * 40.0f, 5.0f + 1.4f, 0.02f);

    const LinkedSweepHit rim = fx.Sweep(0.1f, Vec3d(0.95f, 1.0f, -5.0f));
    ASSERT_TRUE(rim.Hit.Hit);
    EXPECT_EQ(rim.Hit.Entity, kRoomWall) << "the room's wall, as itself";
    EXPECT_FALSE(rim.Through.has_value()) << "it was struck before the plane";
    EXPECT_NEAR(rim.Hit.Point.X, 1.0f, 1e-2f) << "on the rim's edge, not on a wall across the opening";
    EXPECT_NEAR(rim.Hit.Point.Z, 0.0f, 1e-2f);
}

// A sphere low in the room's door reaches the hall's step through the opening
// before its centre reaches the plane: the step stands past the passage.
TEST(LinkedQueriesAtLocalCollision, CarriedGeometryMetBeforeThePlaneIsReportedPastThePassage)
{
    DoorWalls fx(Walls::Flush);
    Box(fx.Physics, kHallStep, Vec3d(39.725f, -0.5f, 0.0f), Vec3d(0.225f, 0.55f, 1.0f));
    fx.Build();
    const LinkedSweepHit swept = fx.Sweep(0.2f, Vec3d(0.0f, 0.2f, -5.0f));
    ASSERT_TRUE(swept.Hit.Hit);
    EXPECT_EQ(swept.Hit.Entity, kHallStep);
    ASSERT_TRUE(swept.Through.has_value());
    EXPECT_LT(swept.Hit.Fraction * 40.0f, swept.Through->Distance) << "met by the sphere's front, short of the plane";
    EXPECT_NEAR(swept.Hit.Point.X, 39.95f, 1e-2f) << "on the step's face, in the hall";
    EXPECT_NEAR(swept.Hit.Point.Y, 0.05f, 1e-2f);
    EXPECT_NEAR(swept.Hit.Point.Z, 0.0f, 1e-2f);
    EXPECT_LT(swept.Hit.Normal.Z, 0.5f);
    EXPECT_GT(swept.Hit.Normal.X, 0.0f) << "facing back out of the hall's door";
    EXPECT_FALSE(swept.Hit.Carried) << "already carried to where the step stands";
}

// A query resumed at an exit meets the exit's set within its reach and the level's beyond it, so
// a shape on the plane of a door set flat on its wall is not stopped by the wall behind it.
TEST(LinkedQueriesAtLocalCollision, AQueryResumedAtAnExitMeetsItsSetThenTheLevel)
{
    DoorWalls fx(Walls::Flush);
    fx.Build();
    const ResolvedLink& door = fx.Links()[0];
    const PhysicsQueries queries(fx.Physics);
    const Vec3d onThePlane(40.0f, 1.0f, 0.0f);
    const Vec3d intoTheHall(-1.0f, 0.0f, 0.0f);

    const LinkedRaycastHit ray =
        RaycastFromLinkExit(queries, fx.Links(), door, DockSide::A, &fx.Sets, onThePlane, intoTheHall, 20.0f, kEverything);
    ASSERT_TRUE(ray.Hit.Hit);
    EXPECT_EQ(ray.Hit.Entity, kHallFar) << "past the set's reach, on the level's";
    EXPECT_NEAR(ray.Hit.Distance, 9.5f, 1e-3f);
    EXPECT_FALSE(ray.Through.has_value());

    const LinkedSweepHit sweep = SweepShapeFromLinkExit(queries, fx.Links(), door, DockSide::A, &fx.Sets,
                                                        CollisionShape::MakeSphere(0.1f), onThePlane, Quatf::Identity(),
                                                        intoTheHall, 20.0f, kEverything);
    ASSERT_TRUE(sweep.Hit.Hit);
    EXPECT_EQ(sweep.Hit.Entity, kHallFar) << "not the wall the door is set on, which its set cuts away";
    EXPECT_NEAR(sweep.Hit.Fraction * 20.0f, 9.4f, 2e-2f);

    const LinkedSweepHit level = SweepShapeFromLinkExit(queries, fx.Links(), door, DockSide::A, nullptr,
                                                        CollisionShape::MakeSphere(0.1f), onThePlane, Quatf::Identity(),
                                                        intoTheHall, 20.0f, kEverything);
    const ShapeSweepHit plain = queries.SweepShape(CollisionShape::MakeSphere(0.1f), onThePlane, Quatf::Identity(),
                                                   intoTheHall, 20.0f, kEverything);
    EXPECT_EQ(plain.Entity, kHallWall) << "the level's wall, which the exit's set cuts away";
    EXPECT_EQ(level.Hit.Entity, plain.Entity) << "with no sets it is the plain query";
    EXPECT_FLOAT_EQ(level.Hit.Fraction, plain.Fraction);
}

// An object the exit's set carried, within the shape's reach behind the plane, is what a sphere
// resting on the plane touches: in the entered aperture's space, where the object stands.
TEST(LinkedQueriesAtLocalCollision, GeometryTheExitsSetCarriedIsReportedInTheEnteredSpaceWithNoPassage)
{
    DoorWalls fx(Walls::Flush);
    Box(fx.Physics, kRoomPillar, Vec3d(0.0f, 1.0f, -0.04f), Vec3d(0.5f, 1.0f, 0.02f));
    fx.Build();
    const LinkedSweepHit swept = SweepShapeFromLinkExit(
        PhysicsQueries(fx.Physics), fx.Links(), fx.Links()[0], DockSide::A, &fx.Sets, CollisionShape::MakeSphere(0.1f),
        Vec3d(40.0f, 1.0f, 0.0f), Quatf::Identity(), Vec3d(-1.0f, 0.0f, 0.0f), 20.0f, kEverything);
    ASSERT_TRUE(swept.Hit.Hit);
    EXPECT_EQ(swept.Hit.Entity, kRoomPillar);
    EXPECT_FALSE(swept.Through.has_value());
    EXPECT_FALSE(swept.Hit.Carried);
    EXPECT_NEAR(swept.Hit.Point.X, 0.0f, 0.03f) << "in the room, not in the hall at x = 40";
    EXPECT_NEAR(swept.Hit.Point.Y, 1.0f, 0.03f);
    EXPECT_GT(swept.Hit.Point.Z, -0.07f) << "on the thin pillar it overlaps";
    EXPECT_LT(swept.Hit.Point.Z, -0.01f);
}

// An object whose contact falls at the edge of the entry set's reach, or the exit's, is met
// once, where it stands, whichever side of the edge the sweep's stretch is cut at.
TEST(LinkedQueriesAtLocalCollision, ASweepStraddlingTheEdgeOfAnApertureSetsReachMeetsWhatIsThereOnce)
{
    constexpr float radius = 0.2f;
    const float edge = LocalCollisionSets::ReachMargin - radius;
    for (const float over : { -0.002f, -0.0001f, 0.0f, 0.0001f, 0.002f })
    {
        DoorWalls room(Walls::Flush);
        // A pillar whose face the sphere's front meets with its centre `over` past the entry's edge.
        Box(room.Physics, kRoomPillar, Vec3d(0.0f, 1.0f, -edge + over + radius + 0.25f), Vec3d(0.3f, 1.0f, 0.25f));
        room.Build();
        const LinkedSweepHit entry = room.Sweep(radius, Vec3d(0.0f, 1.0f, -5.0f));
        ASSERT_TRUE(entry.Hit.Hit) << "entry edge " << over;
        EXPECT_EQ(entry.Hit.Entity, kRoomPillar) << over;
        EXPECT_FALSE(entry.Through.has_value()) << over;
        EXPECT_NEAR(entry.Hit.Fraction * 40.0f, 5.0f - edge + over, 2e-3f) << over;

        DoorWalls hall(Walls::Flush);
        // And one whose face the sphere's front meets past the exit's.
        Box(hall.Physics, kRoomPillar, Vec3d(40.0f - edge - over - radius - 0.25f, 1.0f, 0.0f),
            Vec3d(0.25f, 1.0f, 0.3f));
        hall.Build();
        const LinkedSweepHit exit = hall.Sweep(radius, Vec3d(0.0f, 1.0f, -5.0f));
        ASSERT_TRUE(exit.Hit.Hit) << "exit edge " << over;
        EXPECT_EQ(exit.Hit.Entity, kRoomPillar) << over;
        EXPECT_TRUE(exit.Through.has_value()) << over;
        EXPECT_NEAR(exit.Hit.Fraction * 40.0f, 5.0f + edge + over, 2e-3f) << over;
    }
}

TEST(LinkedQueriesAtLocalCollision, ALinkWhoseSetsWereRefusedGivesNoPassage)
{
    // The four walls, then room for one of the two sets.
    DoorWalls fx(Walls::Recessed, BodiesOf(5));
    fx.Build();
    ASSERT_FALSE(fx.Sets.Find({ kDoor, DockSide::A }));

    const LinkedRaycastHit traced = fx.Ray(Vec3d(0.0f, 2.0f, -5.0f));
    ASSERT_TRUE(traced.Hit.Hit);
    EXPECT_EQ(traced.Hit.Entity, kRoomWall) << "the wall behind the door, as for a crossing it refuses";
    EXPECT_FALSE(traced.Through.has_value());

    const LinkedSweepHit swept = fx.Sweep(0.1f, Vec3d(0.0f, 2.0f, -5.0f));
    ASSERT_TRUE(swept.Hit.Hit);
    EXPECT_EQ(swept.Hit.Entity, kRoomWall);
    EXPECT_FALSE(swept.Through.has_value());
}

TEST(LinkedQueriesAtLocalCollision, ARecessedApertureWithItsSetsPassesAsBefore)
{
    DoorWalls fx(Walls::Recessed);
    fx.Build();
    ASSERT_TRUE(fx.Sets.Find({ kDoor, DockSide::A }));
    const LinkedRaycastHit traced = fx.Ray(Vec3d(0.0f, 2.0f, -5.0f));
    ASSERT_TRUE(traced.Hit.Hit);
    EXPECT_EQ(traced.Hit.Entity, kHallFacing);
    EXPECT_TRUE(traced.Through.has_value());
    const LinkedSweepHit swept = fx.Sweep(0.1f, Vec3d(0.0f, 1.0f, -5.0f));
    ASSERT_TRUE(swept.Hit.Hit);
    EXPECT_EQ(swept.Hit.Entity, kHallFar);
    EXPECT_TRUE(swept.Through.has_value());
}

// A swept shape smaller than QueryShapeReach meets the sets; a larger one meets the
// level's geometry, which at a flush wall is the wall across the opening.
TEST(LinkedQueriesAtLocalCollision, TheQueryShapeReachAtItsBoundary)
{
    DoorWalls fx(Walls::Flush);
    fx.Build();
    const float reach = LocalCollisionSets::QueryShapeReach;
    const LinkedSweepHit within = fx.Sweep(reach - 0.01f, Vec3d(0.0f, 1.0f, -5.0f));
    ASSERT_TRUE(within.Hit.Hit);
    EXPECT_EQ(within.Hit.Entity, kRoomWall);
    EXPECT_NEAR(std::abs(within.Hit.Point.X), 1.0f, 1e-2f) << "the rim of the opening";
    EXPECT_FALSE(within.BeyondReach);

    const LinkedSweepHit beyond = fx.Sweep(reach + 0.01f, Vec3d(0.0f, 1.0f, -5.0f));
    ASSERT_TRUE(beyond.Hit.Hit);
    EXPECT_EQ(beyond.Hit.Entity, kRoomWall);
    EXPECT_NEAR(beyond.Hit.Point.X, 0.0f, 1e-2f) << "the level's wall across the opening";
    EXPECT_TRUE(beyond.BeyondReach) << "reported, as the sphere that stopped at a wall it could have passed";
}

// A shape past the reach is reported where it comes to an aperture whose sets it cannot meet,
// and nowhere it would have met nothing of theirs.
TEST(LinkedQueriesAtLocalCollision, ASweepBeyondTheQueryShapeReachIsReportedOnlyAtAnAperture)
{
    DoorWalls fx(Walls::Flush);
    fx.Build();
    const float large = LocalCollisionSets::QueryShapeReach + 0.01f;

    EXPECT_TRUE(fx.Sweep(large, Vec3d(0.0f, 1.0f, -5.0f)).BeyondReach) << "at the door";
    EXPECT_TRUE(fx.Sweep(large, Vec3d(0.0f, 1.0f, -5.0f), 3.8f).BeyondReach)
        << "its front reaches the plane, short of the wall at the door that it could not have passed";
    EXPECT_FALSE(fx.Sweep(large, Vec3d(0.0f, 1.0f, -5.0f), 3.7f).BeyondReach) << "its front has not come to the plane";
    EXPECT_FALSE(fx.Sweep(large, Vec3d(20.0f, 1.0f, -5.0f)).BeyondReach) << "well beside it";
    EXPECT_FALSE(fx.Sweep(large - 0.02f, Vec3d(0.0f, 1.0f, -5.0f)).BeyondReach) << "a shape the sets serve";
    EXPECT_FALSE(fx.Ray(Vec3d(0.0f, 1.0f, -5.0f)).BeyondReach) << "a ray has no size";

    const LinkedSweepHit unset =
        SweepShapeThroughLinks(PhysicsQueries(fx.Physics), fx.Links(), nullptr, CollisionShape::MakeSphere(large),
                               Vec3d(0.0f, 1.0f, -5.0f), Quatf::Identity(), kIntoTheRoomDoor, 40.0f, kEverything);
    EXPECT_FALSE(unset.BeyondReach) << "with no sets given there is nothing to be beyond";
}

TEST(LinkedQueriesAtLocalCollision, ASweepAtALinkWhoseSetsWereRefusedIsNotBeyondReach)
{
    DoorWalls fx(Walls::Recessed, BodiesOf(5));
    fx.Build();
    ASSERT_FALSE(fx.Sets.Find({ kDoor, DockSide::A }));
    EXPECT_FALSE(fx.Sweep(LocalCollisionSets::QueryShapeReach + 0.01f, Vec3d(0.0f, 1.0f, -5.0f)).BeyondReach);
}

TEST(LinkedQueriesAtLocalCollision, TheAuthoredTraceAnswersThroughAFlushWallsAperture)
{
    DoorWalls fx(Walls::Flush);
    fx.Build();
    const PhysicsQueryOperations queries(fx.Physics, fx.Runtime.Entities(), &fx.Sets);
    const std::optional<PhysicsTraceAnswer> answer =
        queries.Trace(Vec3d(0.0f, 2.0f, -5.0f), kIntoTheRoomDoor, 20.0f, std::nullopt);
    ASSERT_TRUE(answer.has_value());
    ASSERT_TRUE(answer->Hit);
    EXPECT_EQ(answer->Entity, kHallFacing);
    EXPECT_EQ(answer->Link, fx.Links()[0].Link);
    EXPECT_NEAR(answer->Point.X, 38.5f, 1e-3f);
}
