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
    EXPECT_LE(shortOfIt.Through->Distance, length) << "it crosses where it touches, within the sweep";
}

// At a grazing angle the centre would cross far along the plane from where the ball touches. It
// crosses within its radius of where it is, so no stretch of the near room goes unswept.
TEST(LinkedQueryOpening, AGrazingTouchCrossesAtTheNearestPointOfTheOpening)
{
    FlushDoors doors;
    doors.Box(kHallStep, Vec3d(39.87f, 0.0f, 0.0f), Vec3d(0.1f, 1.9f, 0.9f));
    doors.Build();
    const Vec3d grazing = Vec3d(0.0f, 1.0f, 0.08f).Normalized();
    const Vec3d from = Vec3d(0.0f, 0.0f, -0.015f) - grazing * kTick;
    const LinkedSweepHit swept = doors.Sweep(from, grazing);
    ASSERT_TRUE(swept.Hit.Hit);
    EXPECT_EQ(swept.Hit.Entity, kHallStep);
    ASSERT_TRUE(swept.Through.has_value());
    const Vec3d centre = doors.Links[0].AToB.TransformPoint(from + grazing * swept.Through->Distance);
    EXPECT_LE((swept.Through->Exit - centre).Magnitude(), kBall + 1e-3f);
}

// Two doors on one wall, passed over by a ball near enough to touch either: level, set, level,
// set, level, and what stands past them all is met once, at its distance.
TEST(LinkedQueryOpening, ASweepAlongAWallMeetsEachOpeningInItAndTheLevelBetween)
{
    FlushDoors doors;
    doors.Links.push_back(linked_zones::MakeResolvedLink(LinkId{ 0xe2 }, At(Vec3d(3.0f, 0.0f, 0.0f)),
                                                         At(Vec3d(80.0f, 0.0f, 0.0f), 90.0f), Vec2d{ 1.0f, 2.0f }));
    doors.Box(kHallStep, Vec3d(5.5f, 0.0f, -0.25f), Vec3d(0.5f, 1.0f, 0.25f));
    doors.Build();
    ASSERT_TRUE(doors.Sets.Find({ LinkId{ 0xe2 }, DockSide::A }));
    const Vec3d along(1.0f, 0.0f, 0.0f);
    const LinkedSweepHit swept = doors.Sweep(Vec3d(-3.0f, 0.0f, -0.055f), along, 10.0f);
    ASSERT_TRUE(swept.Hit.Hit);
    EXPECT_EQ(swept.Hit.Entity, kHallStep);
    EXPECT_NEAR(swept.Hit.Fraction * 10.0f, 8.0f - kBall, 2e-3f);
    EXPECT_FALSE(swept.Through.has_value());

    // With its front inside an opening it is free until it meets that opening's edge.
    const float into = 0.005f;
    const float atTheEdge = std::sqrt(kBall * kBall - (kBall - into) * (kBall - into));
    for (const float door : { 0.0f, 3.0f })
    {
        const LinkedSweepHit inside = doors.Sweep(Vec3d(door, 0.0f, into - kBall), along, 2.0f);
        ASSERT_TRUE(inside.Hit.Hit) << door;
        EXPECT_EQ(inside.Hit.Entity, kRoomWall) << door;
        EXPECT_NEAR(inside.Hit.Fraction * 2.0f, 1.0f - atTheEdge, 2e-3f) << door;
        EXPECT_FALSE(inside.Through.has_value()) << door;
    }
}

// A post standing on the wall beside the opening, struck as the sweep changes from the level's
// geometry to the set's on the way in, or back on the way out.
TEST(LinkedQueryOpening, WhatStandsWhereASweepChangesGeometryIsMetOnce)
{
    const float edge = 1.0f + kBall + ApertureTolerance::CollisionCut;
    const Vec3d along(1.0f, 0.0f, 0.0f);
    for (const float over : { -0.002f, -0.0001f, 0.0f, 0.0001f, 0.002f })
        for (const float boundary : { -edge, edge })
        {
            FlushDoors doors;
            const float face = boundary + over + kBall;
            doors.Box(kHallStep, Vec3d(face + 0.25f, 0.0f, -0.25f), Vec3d(0.25f, 1.0f, 0.25f));
            doors.Build();
            const LinkedSweepHit swept = doors.Sweep(Vec3d(boundary - 0.5f, 0.0f, -0.055f), along, 1.0f);
            ASSERT_TRUE(swept.Hit.Hit) << boundary << " " << over;
            EXPECT_EQ(swept.Hit.Entity, kHallStep) << boundary << " " << over;
            EXPECT_NEAR(swept.Hit.Fraction, 0.5f + over, 2e-3f) << boundary << " " << over;
            EXPECT_FALSE(swept.Through.has_value()) << boundary << " " << over;
        }
}

TEST(LinkedQueryOpening, AShapeBehindThePlaneMeetsTheWallTheApertureIsSetOn)
{
    FlushDoors doors;
    doors.Build();
    const LinkedSweepHit swept = doors.Sweep(Vec3d(0.0f, 0.0f, 0.7f), Vec3d(0.0f, 0.0f, -1.0f), 1.0f);
    ASSERT_TRUE(swept.Hit.Hit);
    EXPECT_EQ(swept.Hit.Entity, kRoomWall) << "from behind, the wall's back is whole";
    EXPECT_NEAR(swept.Hit.Fraction, 0.2f - kBall, 2e-3f);
    EXPECT_FALSE(swept.Through.has_value());
}

// Out of one door and against a second, whose set carries a post standing in front of its far end:
// one query passes one link, so the post is met where the ball touches it, in the hall.
TEST(LinkedQueryOpening, GeometryTouchedThroughASecondOpeningIsReportedWhereItIsTouched)
{
    FlushDoors doors;
    const Vec3d second(38.0f, 0.0f, 0.0f);
    doors.Links.push_back(linked_zones::MakeResolvedLink(LinkId{ 0xe2 }, At(second, -90.0f),
                                                         At(Vec3d(80.0f, 0.0f, 0.0f)), Vec2d{ 1.0f, 2.0f }));
    doors.Box(kHallStep, Vec3d(80.0f, 0.0f, -0.12f), Vec3d(0.9f, 1.0f, 0.1f));
    doors.Build();
    ASSERT_NEAR(doors.Links[1].FrameA.Normal.X, 1.0f, 1e-4f);
    ASSERT_TRUE(doors.Sets.Find({ LinkId{ 0xe2 }, DockSide::A }));
    const float shortOfThePlane = 2.0f - 0.01f;
    const LinkedSweepHit swept = SweepShapeFromLinkExit(
        PhysicsQueries(doors.Physics), doors.Links, doors.Links[0], DockSide::A, &doors.Sets,
        CollisionShape::MakeSphere(kBall), Vec3d(40.0f, 0.0f, 0.0f), Quatf::Identity(), kOutOfTheHallDoor,
        shortOfThePlane, PhysicsQueryFilter{});
    ASSERT_TRUE(swept.Hit.Hit);
    EXPECT_EQ(swept.Hit.Entity, kHallStep);
    EXPECT_NEAR(swept.Hit.Point.X, 37.98f, 1e-2f) << "behind the second door's plane, not at x = 80";
    EXPECT_GT(swept.Hit.Normal.X, 0.9f) << "facing the ball";
    EXPECT_FALSE(swept.Hit.Carried);
    EXPECT_FALSE(swept.Through.has_value());
}
