// The spring arm: how far it reaches, how it comes back out, and what a link does to its end.

#include "../support/FlushDoors.h"

#include <spatial/arm/SpringArm.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <vector>

using linked_zones::FlushDoors;
using linked_zones::kFlushDoor;
using linked_zones::kHallDoorX;
using linked_zones::kIntoTheRoomDoor;

namespace
{
    constexpr float kBall = 0.2f;
    constexpr float kFrame = 1.0f / 60.0f;
    constexpr float kReturn = 0.15f;
    const EntityId kPost{ 60, 1 };
    const Vec3d kAway(0.0f, 0.0f, -1.0f);

    bool Near(const Vec3d& a, const Vec3d& b, float tolerance = 2e-3f) { return (a - b).Magnitude() < tolerance; }

    struct WallPastExit
    {
        float Distance = 0.0f;
    };

    struct ArmScene : FlushDoors
    {
        ArmScene() { Build(); }

        explicit ArmScene(WallPastExit wall)
        {
            constexpr float halfThickness = 0.05f;
            (void)Box(kPost, Vec3d(kHallDoorX - wall.Distance - halfThickness, 0.0f, 0.0f),
                      Vec3d(halfThickness, 2.0f, 2.0f));
            Build(); // copies the wall into the sets
        }

        SpringArmEnd Extend(const SpringArmReach& reach, float seconds = kFrame)
        {
            return Arm.Extend(PhysicsQueries(Physics), Links, &Sets, reach, seconds);
        }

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
    EXPECT_FALSE(end.Through.has_value());
}

TEST(SpringArm, StopsWhereWhatItHoldsTouches)
{
    ArmScene scene;
    // Beside the door, where the wall is solid.
    const Vec3d from(4.0f, 0.0f, -2.0f);
    EXPECT_TRUE(Near(scene.Extend(Ball(from, kIntoTheRoomDoor, 5.0f)).Position, Vec3d(4.0f, 0.0f, -kBall)));
}

TEST(SpringArm, AskedForNoLengthItsEndIsAtTheOrigin)
{
    ArmScene scene;
    const Vec3d from(0.0f, 0.0f, -2.0f);
    for (const float length : { 0.0f, -2.0f })
    {
        const SpringArmEnd end = scene.Extend(Ball(from, kAway, length));
        EXPECT_EQ(end.Position, from) << length;
        EXPECT_EQ(end.Length, 0.0f) << length;
    }
}

TEST(SpringArm, LeavesOutWhatItIsToldToIgnore)
{
    ArmScene scene;
    (void)scene.Box(kPost, Vec3d(0.0f, 0.0f, -4.0f), Vec3d(1.0f, 1.0f, 0.1f));
    SpringArmReach reach = Ball(Vec3d(0.0f, 0.0f, -2.0f), kAway, 5.0f);
    EXPECT_LT(scene.Extend(reach).Length, 2.0f);
    scene.Arm.Reset();
    reach.Filter.IgnoreEntities = std::span(&kPost, 1);
    EXPECT_FLOAT_EQ(scene.Extend(reach).Length, 5.0f);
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
    const float inOneFrame = coarse.Extend(PhysicsQueries(scene.Physics), scene.Links, &scene.Sets, reach, 0.1f).Length;
    float before = 1.7f;
    float inTenFrames = 0.0f;
    for (int i = 0; i < 10; ++i)
    {
        inTenFrames = scene.Extend(reach, 0.01f).Length;
        EXPECT_GT(inTenFrames, before);
        before = inTenFrames;
    }
    EXPECT_NEAR(inTenFrames, inOneFrame, 1e-3f);
    EXPECT_NEAR(inOneFrame, 1.7f + (5.0f - 1.7f) * (1.0f - std::exp(-0.1f / kReturn)), 2e-3f);
    float settled = 0.0f;
    for (int i = 0; i < 300; ++i)
        settled = scene.Extend(reach).Length;
    EXPECT_FLOAT_EQ(settled, 5.0f) << "it arrives";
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

TEST(SpringArm, ALongerOrShorterReachIsTakenAtOnceAndOnlyWhatItLostComesBackSlowly)
{
    ArmScene scene;
    const Vec3d from(0.0f, 0.0f, -2.0f);
    ASSERT_FLOAT_EQ(scene.Extend(Ball(from, kAway, 5.0f)).Length, 5.0f);
    EXPECT_FLOAT_EQ(scene.Extend(Ball(from, kAway, 6.0f)).Length, 6.0f);
    EXPECT_FLOAT_EQ(scene.Extend(Ball(from, kAway, 5.0f)).Length, 5.0f);

    const PhysicsBodyId post = scene.Box(kPost, Vec3d(0.0f, 0.0f, -4.0f), Vec3d(1.0f, 1.0f, 0.1f));
    ASSERT_NEAR(scene.Extend(Ball(from, kAway, 5.0f)).Length, 1.7f, 2e-3f);
    EXPECT_FLOAT_EQ(scene.Extend(Ball(from, kAway, 1.0f)).Length, 1.0f) << "there is room for all of it";
    ASSERT_NEAR(scene.Extend(Ball(from, kAway, 5.0f)).Length, 1.7f, 2e-3f);
    scene.Physics.RemoveBody(post);
    EXPECT_NEAR(scene.Extend(Ball(from, kAway, 5.5f), 0.0f).Length, 2.2f, 2e-3f) << "still 3.3 m short";
}

TEST(SpringArm, PastALinkTheEndLiesOnTheFarSideAndIsTurnedAsTheLinkTurns)
{
    ArmScene scene;
    SpringArmReach reach = Ball(Vec3d(0.0f, 0.0f, -2.0f), kIntoTheRoomDoor, 5.0f);
    reach.Rotation = Quatf::FromPitchYawRoll(-0.4f, 0.3f, 0.2f);
    const SpringArmEnd end = scene.Extend(reach);
    ASSERT_TRUE(end.Through.has_value());
    EXPECT_EQ(end.Through->Id, kFlushDoor);
    EXPECT_TRUE(Near(end.Position, Vec3d(37.0f, 0.0f, 0.0f)));
    EXPECT_TRUE(end.Rotation.NearlyEquals(scene.Links[0].AToB.Rotation * reach.Rotation, 1e-4f));
    EXPECT_FLOAT_EQ(end.Length, 5.0f);
}

TEST(SpringArm, ComingBackOutItGoesThroughTheLinkWithoutAJump)
{
    ArmScene scene;
    const SpringArmReach reach = Ball(Vec3d(0.0f, 0.0f, -2.0f), kIntoTheRoomDoor, 5.0f);
    const PhysicsBodyId post = scene.Box(kPost, Vec3d(0.0f, 0.0f, -1.0f), Vec3d(1.0f, 1.0f, 0.1f));
    const SpringArmEnd blocked = scene.Extend(reach);
    ASSERT_FALSE(blocked.Through.has_value());
    scene.Physics.RemoveBody(post);
    float before = blocked.Length;
    bool through = false;
    for (int i = 0; i < 200; ++i)
    {
        const SpringArmEnd end = scene.Extend(reach, 0.002f);
        EXPECT_GE(end.Length, before);
        EXPECT_LT(end.Length - before, 0.1f);
        EXPECT_TRUE(!through || end.Through.has_value()) << "it goes through once";
        const Vec3d expected = end.Through ? Vec3d(kHallDoorX - (end.Length - 2.0f), 0.0f, 0.0f)
                                           : Vec3d(0.0f, 0.0f, -2.0f + end.Length);
        EXPECT_TRUE(Near(end.Position, expected));
        before = end.Length;
        through = end.Through.has_value();
    }
    EXPECT_TRUE(through);
}

TEST(SpringArm, WithAWallCloseBehindTheExitItStaysInFrontOfTheAperture)
{
    SpringArmReach reach = Ball(Vec3d(0.0f, 0.0f, -2.0f), kIntoTheRoomDoor, 5.0f);
    reach.ReturnTime = 0.0f;
    SpringArm arm;
    for (const float room : { -0.1f, -0.005f, 0.0f, 0.005f, -0.002f, 0.008f, 0.001f })
    {
        ArmScene scene(WallPastExit{ kBall + room });
        const SpringArmEnd end = arm.Extend(PhysicsQueries(scene.Physics), scene.Links, &scene.Sets, reach, kFrame);
        EXPECT_FALSE(end.Through.has_value()) << room;
        EXPECT_NEAR(end.Position.Z, std::min(room, 0.0f), 2e-3f) << room;
    }
}

TEST(SpringArm, OnceThroughItDoesNotGoBackForAsLittleAsKeptItOut)
{
    const SpringArmReach reach = Ball(Vec3d(0.0f, 0.0f, -2.0f), kIntoTheRoomDoor, 5.0f);
    SpringArm arm;
    {
        ArmScene scene(WallPastExit{ kBall + 0.05f });
        ASSERT_TRUE(arm.Extend(PhysicsQueries(scene.Physics), scene.Links, &scene.Sets, reach, kFrame).Through);
    }
    for (const float room : { 0.005f, 0.008f, 0.003f })
    {
        ArmScene scene(WallPastExit{ kBall + room });
        EXPECT_TRUE(arm.Extend(PhysicsQueries(scene.Physics), scene.Links, &scene.Sets, reach, kFrame).Through)
            << room;
    }
    ArmScene scene(WallPastExit{ kBall - 0.05f });
    EXPECT_FALSE(arm.Extend(PhysicsQueries(scene.Physics), scene.Links, &scene.Sets, reach, kFrame).Through)
        << "no room at all";
}

TEST(SpringArm, ALineOfSightPassesAnEndThatLetsNoTravellerIn)
{
    FlushDoors oneWay(DockDirectionBToA);
    oneWay.Build();
    SpringArmReach reach = Ball(Vec3d(0.0f, 0.0f, -2.0f), kIntoTheRoomDoor, 5.0f);
    SpringArm traveller;
    const PhysicsQueries queries(oneWay.Physics);
    EXPECT_NEAR(traveller.Extend(queries, oneWay.Links, &oneWay.Sets, reach, kFrame).Length, 2.0f - kBall, 2e-3f)
        << "at the wall behind the opening";
    reach.Entry = LinkEntry::Sight;
    SpringArm eye;
    EXPECT_TRUE(eye.Extend(queries, oneWay.Links, &oneWay.Sets, reach, kFrame).Through.has_value());
}
