// The spring arm: how far it reaches, how it comes back out, and what a link does to its end.

#include "../support/FlushDoors.h"

#include <spatial/arm/SpringArm.h>

#include <gtest/gtest.h>

#include <vector>

using linked_zones::FlushDoors;
using linked_zones::kFlushDoor;
using linked_zones::kIntoTheRoomDoor;
using linked_zones::kOutOfTheHallDoor;
using linked_zones::kRoomWall;

namespace
{
    constexpr float kBall = 0.2f;
    constexpr float kFrame = 1.0f / 60.0f;
    constexpr float kReturn = 0.15f;
    const EntityId kPost{ 60, 1 };
    const Vec3d kAway(0.0f, 0.0f, -1.0f);

    bool Near(const Vec3d& a, const Vec3d& b, float tolerance = 2e-3f) { return (a - b).Magnitude() < tolerance; }

    struct ArmScene : FlushDoors
    {
        ArmScene() { Build(); }

        SpringArmEnd Extend(const SpringArmReach& reach, float seconds = kFrame)
        {
            return Arm.Extend(PhysicsQueries(Physics), Links, &Sets, reach, seconds);
        }

        // A thin wall across the hall whose near face is `metres` out from its door.
        PhysicsBodyId WallPastTheExit(float metres)
        {
            return Box(kPost, Place(metres), Vec3d(0.05f, 2.0f, 2.0f));
        }

        void MoveWallPastTheExit(PhysicsBodyId wall, float metres)
        {
            Physics.SetBodyTransform(wall, Place(metres), Quatf::Identity());
        }

        static Vec3d Place(float metres) { return Vec3d(40.0f - metres - 0.05f, 0.0f, 0.0f); }

        SpringArm Arm;
    };

    SpringArmReach Ball(const Vec3d& from, const Vec3d& direction, float length)
    {
        return { .Origin = from,
                 .Direction = direction,
                 .Length = length,
                 .Shape = CollisionShape::MakeSphere(kBall),
                 .ReturnTime = kReturn };
    }
}

TEST(SpringArm, ReachesItsWholeLengthWithNothingInTheWay)
{
    ArmScene scene;
    const SpringArmEnd end = scene.Extend(Ball(Vec3d(0.0f, 0.0f, -2.0f), kAway, 5.0f));
    EXPECT_TRUE(Near(end.Position, Vec3d(0.0f, 0.0f, -7.0f)));
    EXPECT_FLOAT_EQ(end.Length, 5.0f);
    EXPECT_FALSE(end.Stopped);
    EXPECT_FALSE(end.Through.has_value());
}

TEST(SpringArm, StopsWhereWhatItHoldsTouches)
{
    ArmScene scene;
    // Beside the door, where the wall is solid.
    const Vec3d from(4.0f, 0.0f, -2.0f);
    const SpringArmEnd ball = scene.Extend(Ball(from, kIntoTheRoomDoor, 5.0f));
    EXPECT_TRUE(Near(ball.Position, Vec3d(4.0f, 0.0f, -kBall)));
    EXPECT_TRUE(ball.Stopped);
    EXPECT_EQ(ball.StoppedBy, kRoomWall);

    scene.Arm.Reset();
    const SpringArmEnd point = scene.Extend({ .Origin = from, .Direction = kIntoTheRoomDoor, .Length = 5.0f });
    EXPECT_TRUE(Near(point.Position, Vec3d(4.0f, 0.0f, 0.0f))) << "a point has no size";
}

TEST(SpringArm, LeavesOutWhatItIsToldToIgnore)
{
    ArmScene scene;
    (void)scene.Box(kPost, Vec3d(0.0f, 0.0f, -4.0f), Vec3d(1.0f, 1.0f, 0.1f));
    SpringArmReach reach = Ball(Vec3d(0.0f, 0.0f, -2.0f), kAway, 5.0f);
    EXPECT_EQ(scene.Extend(reach).StoppedBy, kPost);
    scene.Arm.Reset();
    reach.Filter.IgnoreEntities = std::span(&kPost, 1);
    EXPECT_FALSE(scene.Extend(reach).Stopped);
}

TEST(SpringArm, ShortensAtOnceAndComesBackOutAtOneRateWhateverTheFrame)
{
    ArmScene scene;
    const Vec3d from(0.0f, 0.0f, -2.0f);
    const SpringArmReach reach = Ball(from, kAway, 5.0f);
    ASSERT_FLOAT_EQ(scene.Extend(reach).Length, 5.0f);

    const PhysicsBodyId post = scene.Box(kPost, Vec3d(0.0f, 0.0f, -4.0f), Vec3d(1.0f, 1.0f, 0.1f));
    EXPECT_NEAR(scene.Extend(reach).Length, 1.7f, 2e-3f) << "in one frame, or it would be in the post";

    scene.Physics.RemoveBody(post);
    SpringArm coarse = scene.Arm;
    const float once = coarse.Extend(PhysicsQueries(scene.Physics), scene.Links, &scene.Sets, reach, 0.1f).Length;
    float before = 1.7f;
    float often = 0.0f;
    for (int i = 0; i < 10; ++i)
    {
        often = scene.Extend(reach, 0.01f).Length;
        EXPECT_GT(often, before);
        before = often;
    }
    EXPECT_NEAR(often, once, 1e-3f);
    EXPECT_LT(once, 5.0f);
    for (int i = 0; i < 300; ++i)
        often = scene.Extend(reach).Length;
    EXPECT_FLOAT_EQ(often, 5.0f) << "it arrives";
}

TEST(SpringArm, WithNoReturnTimeItIsBackAtOnce)
{
    ArmScene scene;
    SpringArmReach reach = Ball(Vec3d(0.0f, 0.0f, -2.0f), kAway, 5.0f);
    reach.ReturnTime = 0.0f;
    const PhysicsBodyId post = scene.Box(kPost, Vec3d(0.0f, 0.0f, -4.0f), Vec3d(1.0f, 1.0f, 0.1f));
    ASSERT_LT(scene.Extend(reach).Length, 2.0f);
    scene.Physics.RemoveBody(post);
    EXPECT_FLOAT_EQ(scene.Extend(reach, 0.0f).Length, 5.0f);
}

TEST(SpringArm, PastALinkTheEndLiesOnTheFarSideAndIsTurnedAsTheLinkTurns)
{
    ArmScene scene;
    const SpringArmEnd end = scene.Extend(Ball(Vec3d(0.0f, 0.0f, -2.0f), kIntoTheRoomDoor, 5.0f));
    ASSERT_TRUE(end.Through.has_value());
    EXPECT_EQ(end.Through->Id, kFlushDoor);
    EXPECT_TRUE(Near(end.Position, Vec3d(37.0f, 0.0f, 0.0f)));
    EXPECT_TRUE(Near(end.Rotation.RotateVector(kIntoTheRoomDoor), kOutOfTheHallDoor));
    EXPECT_FLOAT_EQ(end.Length, 5.0f);
}

TEST(SpringArm, ComingBackOutItGoesThroughTheLinkWithoutAJump)
{
    ArmScene scene;
    const SpringArmReach reach = Ball(Vec3d(0.0f, 0.0f, -2.0f), kIntoTheRoomDoor, 5.0f);
    const PhysicsBodyId post = scene.Box(kPost, Vec3d(0.0f, 0.0f, -1.0f), Vec3d(1.0f, 1.0f, 0.1f));
    ASSERT_FALSE(scene.Extend(reach).Through.has_value());
    scene.Physics.RemoveBody(post);
    float before = 0.0f;
    bool through = false;
    for (int i = 0; i < 200; ++i)
    {
        const SpringArmEnd end = scene.Extend(reach, 0.002f);
        EXPECT_GE(end.Length, before);
        EXPECT_LT(end.Length - before, i == 0 ? 1.0f : 0.1f);
        EXPECT_TRUE(!through || end.Through.has_value()) << "it goes through once";
        // The end is where its length says, in the space it is in.
        const Vec3d expected = end.Through ? Vec3d(40.0f - (end.Length - 2.0f), 0.0f, 0.0f)
                                           : Vec3d(0.0f, 0.0f, -2.0f + end.Length);
        EXPECT_TRUE(Near(end.Position, expected));
        before = end.Length;
        through = end.Through.has_value();
    }
    EXPECT_TRUE(through);
}

TEST(SpringArm, WithAWallCloseBehindTheExitItStaysInFrontOfTheAperture)
{
    ArmScene scene;
    const PhysicsBodyId wall = scene.WallPastTheExit(kBall);
    const SpringArmReach reach = Ball(Vec3d(0.0f, 0.0f, -2.0f), kIntoTheRoomDoor, 5.0f);
    for (const float room : { -0.1f, -0.005f, 0.0f, 0.005f, -0.002f, 0.008f, 0.001f })
    {
        scene.MoveWallPastTheExit(wall, kBall + room);
        const SpringArmEnd end = scene.Extend(reach);
        EXPECT_FALSE(end.Through.has_value()) << room;
        EXPECT_LE(end.Position.Z, 0.0f) << room;
        EXPECT_GT(end.Position.Z, -0.12f) << room;
    }
}

TEST(SpringArm, OnceThroughItDoesNotGoBackForAsLittleAsKeptItOut)
{
    ArmScene scene;
    const PhysicsBodyId wall = scene.WallPastTheExit(kBall + 0.05f);
    const SpringArmReach reach = Ball(Vec3d(0.0f, 0.0f, -2.0f), kIntoTheRoomDoor, 5.0f);
    ASSERT_TRUE(scene.Extend(reach).Through.has_value());
    for (const float room : { 0.005f, 0.008f, 0.003f })
    {
        scene.MoveWallPastTheExit(wall, kBall + room);
        EXPECT_TRUE(scene.Extend(reach).Through.has_value()) << room;
    }
    scene.MoveWallPastTheExit(wall, kBall - 0.05f);
    EXPECT_FALSE(scene.Extend(reach).Through.has_value()) << "no room at all";
}

TEST(SpringArm, ALineOfSightPassesAnEndThatLetsNoTravellerIn)
{
    FlushDoors oneWay(DockDirectionBToA);
    oneWay.Build();
    SpringArmReach reach = Ball(Vec3d(0.0f, 0.0f, -2.0f), kIntoTheRoomDoor, 5.0f);
    SpringArm traveller;
    const PhysicsQueries queries(oneWay.Physics);
    EXPECT_EQ(traveller.Extend(queries, oneWay.Links, &oneWay.Sets, reach, kFrame).StoppedBy, kRoomWall);
    reach.Entry = LinkEntry::Sight;
    SpringArm eye;
    EXPECT_TRUE(eye.Extend(queries, oneWay.Links, &oneWay.Sets, reach, kFrame).Through.has_value());
}
