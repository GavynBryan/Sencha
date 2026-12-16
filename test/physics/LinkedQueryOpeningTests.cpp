// Where a linked query meets the opening of an aperture set flat on a wall: wherever its
// shape could touch the opening, whether or not its centre passes the plane in that query.

#include "../support/LinkedZonesFixture.h"

#include <physics/CollisionShapeCache.h>
#include <physics/LinkedPhysicsQueries.h>
#include <physics/LocalCollisionSets.h>
#include <physics/PhysicsQueries.h>
#include <physics/PhysicsWorld.h>
#include <physics/RigidBodyBinding.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

using linked_zones::At;

namespace
{
    constexpr LinkId kDoor{ 0xe1 };
    constexpr float kBall = 0.05f;
    // A bolt at 8 m/s in one tick of 60 Hz.
    constexpr float kTick = 8.0f / 60.0f;

    const EntityId kRoomWall{ 51, 1 };
    const EntityId kHallWall{ 52, 1 };
    const EntityId kHallStep{ 53, 1 };

    const Vec3d kIntoTheRoomDoor(0.0f, 0.0f, 1.0f);
    const Vec3d kOutOfTheHallDoor(-1.0f, 0.0f, 0.0f);

    // The room's door faces -Z at the origin, spanning x -1..1 and y -2..2; the hall's
    // faces -X at x = 40. Each is set flat on a wall half a metre thick.
    struct FlushDoors
    {
        explicit FlushDoors(std::uint32_t directions = DockDirectionBoth)
            : Links{ linked_zones::MakeResolvedLink(kDoor, At(Vec3d::Zero()), At(Vec3d(40.0f, 0.0f, 0.0f), 90.0f),
                                                    Vec2d{ 1.0f, 2.0f }, directions) }
        {
            Physics.SetShapeCache(&Shapes);
            Box(kRoomWall, Vec3d(0.0f, 0.0f, 0.25f), Vec3d(6.0f, 4.0f, 0.25f));
            Box(kHallWall, Vec3d(40.25f, 0.0f, 0.0f), Vec3d(0.25f, 4.0f, 6.0f));
        }

        void Box(EntityId entity, const Vec3d& centre, const Vec3d& half)
        {
            BodyDesc box;
            box.Shape = CollisionShape::MakeBox(half);
            box.Position = centre;
            box.Motion = BodyMotion::Static;
            box.Layer = CollisionLayer::Static;
            box.UserData = PackEntity(entity);
            ASSERT_TRUE(Physics.AddBody(box).IsValid());
        }

        void Build()
        {
            Sets.Reconcile(Links);
            (void)Sets.BuildPending();
            ASSERT_TRUE(Sets.Find({ kDoor, DockSide::A }));
        }

        LinkedSweepHit Sweep(const Vec3d& from, const Vec3d& direction, float length = kTick) const
        {
            return SweepShapeThroughLinks(PhysicsQueries(Physics), Links, &Sets, CollisionShape::MakeSphere(kBall), from,
                                          Quatf::Identity(), direction, length, PhysicsQueryFilter{});
        }

        PhysicsWorld Physics;
        CollisionShapeCache Shapes;
        LocalCollisionSets Sets{ Physics, Shapes };
        std::vector<ResolvedLink> Links;
    };
}

// Centre distances a tick may end at, either side of where the ball first touches the plane.
TEST(LinkedQueryOpening, ASweepEndingShortOfTheApertureDoesNotMeetTheWallItIsSetOn)
{
    FlushDoors doors;
    doors.Build();
    for (const float gap : { 0.07f, 0.0501f, 0.05f, 0.04f, 0.02f, 0.005f, 0.0001f, 0.0f })
    {
        const LinkedSweepHit swept = doors.Sweep(Vec3d(0.0f, 0.0f, -(kTick + gap)), kIntoTheRoomDoor);
        EXPECT_FALSE(swept.Hit.Hit) << "ends " << gap << " m short";
        EXPECT_FALSE(swept.Through.has_value()) << "ends " << gap << " m short";
    }
    const LinkedSweepHit crossing = doors.Sweep(Vec3d(0.0f, 0.0f, -kTick + 0.02f), kIntoTheRoomDoor);
    EXPECT_FALSE(crossing.Hit.Hit);
    EXPECT_TRUE(crossing.Through.has_value());
}

TEST(LinkedQueryOpening, ASweepStartingAtTheApertureItLeftDoesNotMeetTheWallItIsSetOn)
{
    FlushDoors doors;
    doors.Build();
    const float slant = 0.9995f;
    const Vec3d grazing(-std::sqrt(1.0f - slant * slant), 0.0f, slant);
    for (const float gap : { 0.0f, 0.0001f, 0.005f, 0.02f, 0.04f, 0.06f })
        for (const Vec3d& direction : { kOutOfTheHallDoor, grazing })
            EXPECT_FALSE(doors.Sweep(Vec3d(40.0f - gap, 0.0f, 0.0f), direction).Hit.Hit)
                << gap << " m out, leaving along x " << direction.X;
}

TEST(LinkedQueryOpening, TheRimAndTheWallBesideItAreSolidHoweverTheSweepEnds)
{
    FlushDoors doors;
    doors.Build();
    for (const float gap : { -0.04f, 0.0f, 0.005f, 0.02f, 0.04f })
        for (const float x : { 0.97f, 1.02f, 1.2f })
        {
            const LinkedSweepHit swept = doors.Sweep(Vec3d(x, 0.0f, -(kTick + gap)), kIntoTheRoomDoor);
            const float overlap = std::sqrt(std::max(kBall * kBall - std::max(1.0f - x, 0.0f) * (1.0f - x), 0.0f));
            if (gap >= overlap - 1e-3f)
                continue;
            ASSERT_TRUE(swept.Hit.Hit) << "at x " << x << ", ends " << gap << " m short";
            EXPECT_EQ(swept.Hit.Entity, kRoomWall) << x;
            EXPECT_GE(swept.Hit.Point.X, 1.0f - 1e-3f) << "on the wall or its edge, never across the opening";
        }
}

TEST(LinkedQueryOpening, AnEndThatLetsNothingInIsSolidToWhatComesAndOpenToWhatLeaves)
{
    FlushDoors doors(DockDirectionAToB);
    doors.Build();
    const Vec3d intoTheHallDoor(1.0f, 0.0f, 0.0f);
    for (const float gap : { -0.02f, 0.0f, 0.02f, 0.04f })
    {
        const LinkedSweepHit entering = doors.Sweep(Vec3d(40.0f - kTick - gap, 0.0f, 0.0f), intoTheHallDoor);
        ASSERT_TRUE(entering.Hit.Hit) << gap;
        EXPECT_EQ(entering.Hit.Entity, kHallWall) << gap;
        EXPECT_FALSE(entering.Through.has_value()) << gap;
    }
    EXPECT_FALSE(doors.Sweep(Vec3d(39.98f, 0.0f, 0.0f), kOutOfTheHallDoor).Hit.Hit);
}

// A step 3 cm in front of the hall's door: the ball's front is on it while its centre is
// still 2 cm in front of the room's. It is met as it would be had the tick ended later.
TEST(LinkedQueryOpening, GeometryTouchedThroughTheOpeningBeforeTheCentreCrossesIsPastThePassage)
{
    FlushDoors doors;
    doors.Box(kHallStep, Vec3d(39.87f, 0.0f, 0.0f), Vec3d(0.1f, 1.0f, 1.0f));
    doors.Build();
    const float length = kTick;
    const LinkedSweepHit shortOfIt = doors.Sweep(Vec3d(0.0f, 0.0f, -(length + 0.01f)), kIntoTheRoomDoor, length);
    const LinkedSweepHit across = doors.Sweep(Vec3d(0.0f, 0.0f, -(length - 0.05f)), kIntoTheRoomDoor, length);
    for (const LinkedSweepHit& swept : { shortOfIt, across })
    {
        ASSERT_TRUE(swept.Hit.Hit);
        EXPECT_EQ(swept.Hit.Entity, kHallStep);
        EXPECT_NEAR(swept.Hit.Point.X, 39.97f, 1e-2f) << "where the step stands";
        ASSERT_TRUE(swept.Through.has_value());
        EXPECT_EQ(swept.Through->Id, kDoor);
        EXPECT_EQ(swept.Through->Entered, DockSide::A);
        EXPECT_NEAR(swept.Through->Exit.X, 40.0f, 1e-3f);
        EXPECT_NEAR(swept.Through->ExitDirection.X, -1.0f, 1e-3f);
    }
    EXPECT_NEAR(shortOfIt.Through->Distance, length + 0.01f, 1e-3f) << "past the end of the sweep";
}
