// Carrying a body in front of a character (docs/gameplay/carrying.md).

#include "CarryScene.h"

#include <physics/CollisionShapeCache.h>
#include <world/relocation/Relocation.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <limits>
#include <numbers>
#include <tuple>
#include <utility>

namespace
{
constexpr float kPi = std::numbers::pi_v<float>;
constexpr int kDelayTicks = static_cast<int>(BodyCarrySystem::BreakDelay / CarryScene::kDt);

Vec3d Along(float yaw)
{
    return Quatf::FromAxisAngle(Vec3d::Up(), yaw).RotateVector(Vec3d::Forward());
}

float FlatDistance(const Vec3d& a, const Vec3d& b)
{
    return Vec3d(a.X - b.X, 0.0f, a.Z - b.Z).Magnitude();
}

// A wall ten centimetres thick beyond the held body, and the body turned as far into it as it goes.
struct Walled : CarryScene
{
    static constexpr float kNear = -1.8f;

    Walled() { (void)Solid(At(Vec3d(0.0f, 2.0f, kNear - 0.05f)), Vec3d(8.0f, 2.0f, 0.05f), std::nullopt); }
};
} // namespace

TEST(Carry, NothingIsAddedToACharacterThatNeverCarries)
{
    CarryScene scene;
    const EntityId character = scene.Character(Vec3d::Zero());
    scene.Tick(10);
    EXPECT_FALSE(scene.Reader().HasComponent<BodyCarry>(character));
    EXPECT_FALSE(scene.Verbs.Carrying(character));
    EXPECT_FALSE(scene.Verbs.Body(character).has_value());
    EXPECT_TRUE(Refused(scene.Drop(character), CarryRefusal::NotCarrying));
}

TEST(Carry, WhatIsTakenIsHeldInFrontOfTheAim)
{
    CarryScene scene;
    scene.Carried(10.0f);
    const Vec3d eye = AimOf(scene.Reader(), scene.Carrier).Origin;
    const Vec3d at = scene.PoseOf(scene.Body).Position;
    EXPECT_NEAR(eye.Z - at.Z, 1.0f + 0.25f, 0.01f) << "its near side is at the hold distance";
    EXPECT_NEAR(at.Y, eye.Y, 0.02f);
    EXPECT_TRUE(scene.Verbs.Carrying(scene.Carrier));
    EXPECT_EQ(scene.Verbs.Body(scene.Carrier), scene.Body);
}

TEST(Carry, ABigBodyIsHeldFurtherOut)
{
    CarryScene scene;
    scene.Carried(10.0f, 0.6f);
    const float ahead = AimOf(scene.Reader(), scene.Carrier).Origin.Z - scene.PoseOf(scene.Body).Position.Z;
    EXPECT_NEAR(ahead, 1.0f + 0.6f, 0.01f);
}

TEST(Carry, ItKeepsItsTurnToTheCarrier)
{
    CarryScene scene;
    scene.Carrier = scene.Character(Vec3d::Zero());
    const Quatf leaning = Quatf::FromPitchYawRoll(0.0f, 0.4f, 0.0f);
    scene.Body = scene.Solid(CarryScene::At(Vec3d(0.0f, 0.26f, -1.6f), leaning), Vec3d(0.25f, 0.25f, 0.25f),
                             BodyMotion::Dynamic);
    scene.Tick(2);
    ASSERT_TRUE(scene.Take(scene.Carrier, scene.Body).Accepted());
    for (int tick = 1; tick <= 30; ++tick)
    {
        scene.Look(scene.Carrier, tick / 30.0f);
        scene.Tick();
    }
    scene.Tick(60);
    const Vec3d facing = scene.PoseOf(scene.Body).Rotation.RotateVector(Vec3d::Forward());
    EXPECT_GT(facing.Dot(Along(1.4f)), 0.9999f);
}

TEST(Carry, LookingStraightDownOrUpKeepsItOffTheCarrier)
{
    CarryScene scene;
    scene.Carried(10.0f);
    for (const float pitch : { -1.5f, 1.4f })
    {
        scene.Look(scene.Carrier, 0.0f, pitch);
        scene.Tick(90);
        ASSERT_TRUE(scene.IsHeld(scene.Carrier));
        const Vec3d at = scene.PoseOf(scene.Body).Position;
        const Vec3d feet = scene.Feet(scene.Carrier);
        EXPECT_GT(FlatDistance(at, feet), 0.35f);
        EXPECT_EQ(at.Y > feet.Y + CarryScene::kStand, pitch > 0.0f);
        EXPECT_LT(scene.Off(), 0.03f) << "and it is where it is held";
    }
}

TEST(Carry, AWalkingCarriersLoadDoesNotTrail)
{
    CarryScene scene;
    scene.Carried(30.0f);
    const float atRest = scene.Off();
    scene.Walk(scene.Carrier, Vec3d(0.0f, 0.0f, -5.0f));
    scene.Tick(60);
    for (int tick = 0; tick < 60; ++tick)
    {
        scene.Tick();
        ASSERT_LT(scene.Off(), atRest + 0.01f) << tick;
    }
    EXPECT_LT(scene.Feet(scene.Carrier).Z, -9.0f);
}

TEST(Carry, ALoadStartsAndStopsWithItsCarrier)
{
    for (const auto& [mass, half] : { std::pair{ 5.0f, 0.15f }, { 80.0f, 0.35f } })
    {
        SCOPED_TRACE(mass);
        CarryScene scene;
        scene.Carried(mass, half);
        const float atRest = scene.Off();
        for (const float speed : { -5.0f, 0.0f, 5.0f, 0.0f })
        {
            scene.Walk(scene.Carrier, Vec3d(0.0f, 0.0f, speed));
            for (int tick = 0; tick < 40; ++tick)
            {
                scene.Tick();
                ASSERT_LT(scene.Off(), atRest + 0.005f) << speed << " tick " << tick;
            }
        }
    }
}

TEST(Carry, ALoadFollowsACrouchAndDoesNotPassIt)
{
    for (const auto& [mass, half, by] : { std::tuple{ 5.0f, 0.15f, -0.6f }, { 5.0f, 0.15f, 0.6f },
                                          { 30.0f, 0.25f, -0.6f }, { 80.0f, 0.35f, -0.6f }, { 80.0f, 0.35f, 0.6f } })
    {
        SCOPED_TRACE(testing::Message() << mass << " kg by " << by);
        CarryScene scene;
        scene.Carried(mass, half);
        const float before = scene.PoseOf(scene.Body).Position.Y;
        float furthest = 0.0f;
        for (int tick = 1; tick <= 90; ++tick)
        {
            const float done = std::min(1.0f, static_cast<float>(tick) / 9.0f);
            scene.Entities().TryGet<AimOrigin>(scene.Carrier)->Offset.Y = CarryScene::kEye + by * done;
            scene.Tick();
            furthest = std::max(furthest, (scene.PoseOf(scene.Body).Position.Y - before) / by);
        }
        EXPECT_NEAR(scene.PoseOf(scene.Body).Position.Y - before, by, 0.01f);
        EXPECT_LT(furthest, 1.02f);
    }
}

TEST(Carry, WhatAWallHoldsIsNotThrownBackWhenItsCarrierStops)
{
    CarryScene scene;
    scene.Solid(CarryScene::At(Vec3d(0.0f, 1.0f, -2.5f)), Vec3d(3.0f, 1.0f, 0.1f), std::nullopt);
    scene.Carried(80.0f, 0.35f);
    scene.Walk(scene.Carrier, Vec3d(0.0f, 0.0f, -3.0f));
    scene.Tick(20);
    const float against = scene.PoseOf(scene.Body).Position.Z;
    scene.Walk(scene.Carrier, Vec3d::Zero());
    for (int tick = 0; tick < 30; ++tick)
    {
        scene.Tick();
        ASSERT_NEAR(scene.PoseOf(scene.Body).Position.Z, against, 0.03f) << tick;
    }
}

TEST(Carry, ACarrierOnASlowerClockIsFollowedToo)
{
    CarryScene scene;
    scene.Carried(30.0f);
    scene.Entities().AddComponent<ActorTimeDilated>(scene.Carrier, ActorTimeDilated{});
    scene.Tick(30);
    const float atRest = scene.Off();
    scene.Walk(scene.Carrier, Vec3d(0.0f, 0.0f, -5.0f));
    scene.Tick(60);
    for (int tick = 0; tick < 60; ++tick)
    {
        scene.Tick();
        ASSERT_LT(scene.Off(), atRest + 0.01f) << tick;
    }
    EXPECT_NEAR(scene.Feet(scene.Carrier).Z, -5.0f * CarryScene::kSlowed * 2.0f, 0.1f);
}

// Turned faster than its force limit can bend its path, a body would leave along the tangent.
TEST(Carry, AHalfTurnBringsItRoundItsCarrierAndTheHeavierTheLater)
{
    int before = -1;
    for (const auto& [mass, half] : { std::pair{ 5.0f, 0.15f }, { 30.0f, 0.25f }, { 80.0f, 0.35f } })
    {
        SCOPED_TRACE(mass);
        CarryScene scene;
        scene.Carried(mass, half);
        const auto fromCarrier = [&] {
            return FlatDistance(scene.PoseOf(scene.Body).Position, scene.Feet(scene.Carrier));
        };
        const float arm = fromCarrier();
        int settled = 0;
        for (int tick = 1; tick <= 120; ++tick)
        {
            scene.Look(scene.Carrier, kPi * std::min(1.0f, static_cast<float>(tick) / 60.0f));
            scene.Tick();
            ASSERT_NEAR(fromCarrier(), arm, 0.1f) << tick;
            if (scene.Off() > 0.05f)
                settled = tick;
        }
        ASSERT_TRUE(scene.IsHeld(scene.Carrier));
        EXPECT_GT(settled, before);
        EXPECT_LT(settled, 100);
        before = settled;
    }
}

TEST(Carry, ASwingKeepsUpWithWhatItCanAndNeverPassesWhereItGoes)
{
    for (const float force : { 1500.0f, std::numeric_limits<float>::infinity(), 0.0f })
    {
        SCOPED_TRACE(force);
        const SwingLimits limits = SwingLimitsOf(force, 30.0f, 1.25f);
        CarrySwing swing;
        float reached = 0.0f;
        for (int tick = 0; tick < 120; ++tick)
        {
            swing.Follow({ 3.0f, -0.5f }, limits, limits, CarryScene::kDt);
            ASSERT_GE(swing.Heading.Yaw, reached);
            ASSERT_LE(swing.Heading.Yaw, 3.0f + 1e-4f);
            ASSERT_LE(std::abs(swing.Rate.Yaw), std::max(limits.Speed, 0.0f) + 1e-3f);
            reached = swing.Heading.Yaw;
        }
        EXPECT_NEAR(swing.Heading.Yaw, force > 0.0f ? 3.0f : 0.0f, 1e-3f);
        EXPECT_NEAR(swing.Heading.Pitch, force > 0.0f ? -0.5f : 0.0f, 1e-3f);
    }
}

TEST(Carry, ASwingGoesTheShortWayRoundAndTurnsBack)
{
    const SwingLimits limits = SwingLimitsOf(1500.0f, 30.0f, 1.25f);
    CarrySwing swing{ .Heading = { 3.0f, 0.0f } };
    for (int tick = 0; tick < 10; ++tick)
        swing.Follow({ -2.0f, 0.0f }, limits, limits, CarryScene::kDt);
    EXPECT_GT(swing.Heading.Yaw, 3.0f);
    const float turning = swing.Rate.Yaw;
    swing.Follow({ 2.0f, 0.0f }, limits, limits, CarryScene::kDt);
    EXPECT_GT(swing.Rate.Yaw, 0.0f) << "a heavy body does not turn back at once";
    EXPECT_LT(swing.Rate.Yaw, turning);
    for (int tick = 0; tick < 120; ++tick)
        swing.Follow({ 2.0f, 0.0f }, limits, limits, CarryScene::kDt);
    EXPECT_NEAR(std::remainder(swing.Heading.Yaw - 2.0f, 2.0f * kPi), 0.0f, 1e-3f);
}

TEST(Carry, AWallStopsIt)
{
    Walled scene;
    scene.Carried(10.0f);
    scene.Walk(scene.Carrier, Vec3d(0.0f, 0.0f, -2.0f));
    for (int tick = 0; tick < 60; ++tick)
    {
        scene.Tick();
        ASSERT_GT(scene.PoseOf(scene.Body).Position.Z - 0.25f, Walled::kNear - 0.03f) << tick;
    }
    EXPECT_TRUE(scene.IsHeld(scene.Carrier)) << "pressed against it, but within the break distance";
}

TEST(Carry, TurningDoesNotForceItThroughAThinWall)
{
    for (const float mass : { 1.0f, 80.0f })
    {
        SCOPED_TRACE(mass);
        Walled scene;
        scene.Carrier = scene.Character(Vec3d(0.0f, 0.0f, Walled::kNear + 0.5f));
        scene.Body = scene.Box(Vec3d(0.0f, 0.26f, 1.0f), mass);
        scene.Look(scene.Carrier, kPi);
        scene.Tick(2);
        ASSERT_TRUE(scene.Take(scene.Carrier, scene.Body).Accepted());
        scene.Tick(60);
        for (int turn = 0; turn < 6; ++turn)
            for (int tick = 1; tick <= 12; ++tick)
            {
                scene.Look(scene.Carrier, kPi * (1.0f + static_cast<float>(turn) + tick / 12.0f));
                scene.Tick();
                ASSERT_GT(scene.PoseOf(scene.Body).Position.Z, Walled::kNear) << turn << " " << tick;
            }
    }
}

TEST(Carry, ItPushesALightBodyAndNotAHeavyOne)
{
    for (const float mass : { 5.0f, 5000.0f })
    {
        SCOPED_TRACE(mass);
        CarryScene scene;
        scene.Carried(20.0f);
        const EntityId other = scene.Box(Vec3d(0.0f, 1.0f, -3.0f), mass, 1.0f);
        scene.Tick(30);
        const float before = scene.PoseOf(other).Position.Z;
        scene.Walk(scene.Carrier, Vec3d(0.0f, 0.0f, -1.0f));
        scene.Tick(70);
        const float pushed = before - scene.PoseOf(other).Position.Z;
        if (mass < 100.0f)
            EXPECT_GT(pushed, 0.2f);
        else
            EXPECT_LT(pushed, 0.02f);
    }
}

TEST(Carry, ItIsLetGoWhenItStaysPastTheBreakDistance)
{
    CarryScene scene;
    scene.Carried(10.0f);
    // The carrier backs away from a wall that comes between the two of them.
    (void)scene.Solid(CarryScene::At(Vec3d(0.0f, 2.0f, -0.6f)), Vec3d(8.0f, 2.0f, 0.05f), std::nullopt);
    scene.Walk(scene.Carrier, Vec3d(0.0f, 0.0f, 4.0f));
    int past = 0;
    int ticks = 0;
    for (; ticks < 200 && scene.IsHeld(scene.Carrier); ++ticks)
    {
        past += scene.Off() > 1.0f ? 1 : 0;
        scene.Tick();
    }
    EXPECT_TRUE(scene.IsOver(scene.Carrier));
    EXPECT_NEAR(past, kDelayTicks, 3);
    EXPECT_FALSE(scene.Simulation().IsConstraintValid(scene.Carry.ConstraintOf(scene.Carrier)));
}

TEST(Carry, AHeavyBodyStillOnItsWayIsNotLetGo)
{
    for (const float mass : { 80.0f, 100.0f })
    {
        SCOPED_TRACE(mass);
        CarryScene scene;
        scene.Carrier = scene.Character(Vec3d::Zero());
        scene.Body = scene.Box(Vec3d(0.0f, 0.36f, -1.6f), mass, 0.35f);
        scene.Tick(2);
        ASSERT_TRUE(scene.Take(scene.Carrier, scene.Body).Accepted());
        scene.Look(scene.Carrier, 0.0f, 1.2f);
        ASSERT_GT(scene.Off(), 2.0f);
        scene.Tick(180);
        ASSERT_TRUE(scene.IsHeld(scene.Carrier));
        EXPECT_LT(scene.Off(), 0.05f);
        // Held there, it follows the look down and up again.
        for (const float pitch : { -0.7f, 1.2f })
        {
            for (int tick = 1; tick <= 90; ++tick)
            {
                const float done = static_cast<float>(tick) / 90.0f;
                scene.Look(scene.Carrier, 0.0f, pitch * done + (0.5f - pitch) * (1.0f - done));
                scene.Tick();
            }
            scene.Tick(90);
            ASSERT_TRUE(scene.IsHeld(scene.Carrier));
            EXPECT_LT(scene.Off(), 0.05f);
        }
    }
}

// Where it is held lags behind the look, and it is the look it is too far from.
TEST(Carry, TurningAwayFasterThanABodyComesRoundLetsItGo)
{
    const auto isKept = [](float mass, float half, float seconds) {
        CarryScene scene;
        scene.Carried(mass, half);
        for (int tick = 1; tick <= 180; ++tick)
        {
            scene.Look(scene.Carrier, kPi * std::min(1.0f, static_cast<float>(tick) * CarryScene::kDt / seconds));
            scene.Tick();
        }
        return scene.IsHeld(scene.Carrier);
    };
    EXPECT_TRUE(isKept(5.0f, 0.15f, 0.15f));
    EXPECT_FALSE(isKept(30.0f, 0.25f, 0.2f));
    EXPECT_TRUE(isKept(30.0f, 0.25f, 0.6f));
    EXPECT_FALSE(isKept(80.0f, 0.35f, 0.6f));
    EXPECT_TRUE(isKept(80.0f, 0.35f, 1.0f));
}

TEST(Carry, AMomentPastTheBreakDistanceDoesNotLetGo)
{
    CarryScene scene;
    scene.Carried(5.0f);
    int past = 0;
    for (int turn = 1; turn <= 10; ++turn)
    {
        scene.Look(scene.Carrier, turn % 2 == 0 ? 0.0f : 3.0f);
        for (int tick = 0; tick < kDelayTicks; ++tick)
        {
            scene.Tick();
            ASSERT_TRUE(scene.IsHeld(scene.Carrier)) << "each moment is counted from the start";
            past += scene.Off() > BodyCarry{}.BreakDistance ? 1 : 0;
        }
    }
    EXPECT_GT(past, 2 * kDelayTicks);
}

TEST(Carry, WhatCannotBeCarriedIsRefusedWithTheReason)
{
    CarryScene scene;
    const EntityId carrier = scene.Character(Vec3d::Zero());
    const EntityId heavy = scene.Box(Vec3d(0.0f, 0.26f, -1.5f), 100.5f);
    const EntityId far = scene.Box(Vec3d(0.0f, 0.26f, -4.5f), 5.0f);
    const EntityId wall = scene.Solid(CarryScene::At(Vec3d(1.5f, 0.5f, 0.0f)), Vec3d(0.2f, 0.5f, 0.2f), std::nullopt);
    const EntityId lift = scene.Solid(CarryScene::At(Vec3d(-1.5f, 0.5f, 0.0f)), Vec3d(0.2f, 0.5f, 0.2f),
                                      BodyMotion::Kinematic);
    scene.Tick(2);
    EXPECT_TRUE(Refused(scene.Take(carrier, heavy), CarryRefusal::TooHeavy));
    EXPECT_TRUE(Refused(scene.Take(carrier, far), CarryRefusal::OutOfReach));
    EXPECT_TRUE(Refused(scene.Take(carrier, wall), CarryRefusal::NotDynamic));
    EXPECT_TRUE(Refused(scene.Take(carrier, lift), CarryRefusal::NotDynamic));
    EXPECT_TRUE(Refused(scene.Take(carrier, scene.Character(Vec3d(0.0f, 0.0f, 2.0f))),
                                    CarryRefusal::NotDynamic));
    EXPECT_EQ(scene.Take(carrier, carrier).Status, VerbAdmission::InvalidArguments);
    EXPECT_FALSE(scene.Reader().HasComponent<BodyCarry>(carrier));
}

TEST(Carry, OfTwoCarriersAfterOneBodyTheFirstHasIt)
{
    CarryScene scene;
    const EntityId first = scene.Character(Vec3d::Zero());
    const EntityId second = scene.Character(Vec3d(0.0f, 0.0f, -3.0f));
    const EntityId body = scene.Box(Vec3d(0.0f, 0.26f, -1.5f), 5.0f);
    const EntityId another = scene.Box(Vec3d(1.0f, 0.26f, -1.0f), 5.0f);
    scene.Tick(2);
    EXPECT_TRUE(scene.Take(first, body).Accepted());
    EXPECT_TRUE(Refused(scene.Take(second, body), CarryRefusal::AlreadyCarried));
    EXPECT_TRUE(Refused(scene.Take(first, another), CarryRefusal::AlreadyCarrying));
    scene.Tick();
    EXPECT_EQ(scene.Carry.HeldCount(), 1u);
    EXPECT_TRUE(scene.Drop(first).Accepted());
    EXPECT_TRUE(scene.Take(second, body).Accepted()) << "and once it is let go, anyone may";
    scene.Tick();
    EXPECT_TRUE(scene.IsHeld(second));
    EXPECT_FALSE(scene.IsHeld(first));
}

TEST(Carry, ACarrierCannotTakeWhatItStandsOn)
{
    CarryScene scene;
    const EntityId crate = scene.Box(Vec3d(0.0f, 0.5f, 0.0f), 60.0f, 0.5f);
    const EntityId carrier = scene.Character(Vec3d(0.0f, 1.05f, 0.0f));
    scene.Tick(30);
    ASSERT_EQ(scene.Reader().TryGet<SupportState>(carrier)->Surface, crate);
    EXPECT_TRUE(Refused(scene.Take(carrier, crate), CarryRefusal::StoodOn));
}

TEST(Carry, TheCarrierNeitherFeelsNorStandsOnWhatItCarries)
{
    CarryScene scene;
    scene.Carried(60.0f, 0.5f);
    // Brought over the carrier from behind and below, again and again.
    for (int tick = 0; tick < 240; ++tick)
    {
        scene.Look(scene.Carrier, tick * 0.35f, tick % 60 < 30 ? -1.5f : 0.3f);
        scene.Walk(scene.Carrier, Vec3d(0.0f, tick % 40 == 0 ? 3.0f : 0.0f, 0.0f));
        scene.Tick();
        ASSERT_LT(scene.Feet(scene.Carrier).Y, 0.6f) << tick;
        ASSERT_LT(FlatDistance(scene.Feet(scene.Carrier), Vec3d::Zero()), 0.01f) << tick;
        ASSERT_NE(scene.Reader().TryGet<SupportState>(scene.Carrier)->Surface, scene.Body) << tick;
    }
}

TEST(Carry, AnotherCharacterStillMeetsIt)
{
    CarryScene scene;
    scene.Carried(80.0f, 0.5f);
    const EntityId other = scene.Character(Vec3d(1.5f, 0.0f, scene.PoseOf(scene.Body).Position.Z));
    scene.Tick(5);
    scene.Walk(other, Vec3d(-1.0f, 0.0f, 0.0f));
    scene.Tick(120);
    EXPECT_GT(scene.Feet(other).X, 0.3f) << "two metres' walk ends at the crate";
}

TEST(Carry, LettingGoWhileTheyOverlapLaunchesNeither)
{
    CarryScene scene;
    scene.Carried(60.0f, 0.5f);
    const float below = 0.5f;
    (void)scene.Solid(CarryScene::At(Vec3d(0.0f, 2.0f, -1.2f)), Vec3d(8.0f, 2.0f, 0.05f), std::nullopt);
    // Not where it is held: inside the carrier, as a wall would press it.
    scene.Simulation().SetBodyTransform(scene.BodyOf(scene.Body), Vec3d(0.2f, below, 0.0f), Quatf::Identity());
    scene.Simulation().SetLinearVelocity(scene.BodyOf(scene.Body), Vec3d::Zero());
    ASSERT_TRUE(scene.Drop(scene.Carrier).Accepted());
    for (int tick = 0; tick < 60; ++tick)
    {
        scene.Tick();
        ASSERT_LT(scene.Feet(scene.Carrier).Magnitude(), 0.03f) << tick;
        ASSERT_LT(scene.Simulation().GetLinearVelocity(scene.BodyOf(scene.Body)).Magnitude(), 0.3f) << tick;
    }

    scene.Walk(scene.Carrier, Vec3d(2.0f, 0.0f, 0.0f));
    scene.Tick(90);
    ASSERT_GT(scene.Feet(scene.Carrier).X, 2.5f) << "it walks out of it";
    scene.Walk(scene.Carrier, Vec3d(-0.5f, 0.0f, 0.0f));
    scene.Tick(300);
    EXPECT_GT(scene.Feet(scene.Carrier).X - scene.PoseOf(scene.Body).Position.X, 0.7f) << "and meets it on the way back";
}

TEST(Carry, TakingItUpAgainBeforeTheyArePartedKeepsThemApart)
{
    CarryScene scene;
    scene.Carried(60.0f, 0.5f);
    scene.Simulation().SetBodyTransform(scene.BodyOf(scene.Body), Vec3d(0.2f, 0.5f, 0.0f), Quatf::Identity());
    ASSERT_TRUE(scene.Drop(scene.Carrier).Accepted());
    scene.Tick(2);
    ASSERT_TRUE(scene.Take(scene.Carrier, scene.Body).Accepted());
    scene.Tick(90);
    ASSERT_TRUE(scene.IsHeld(scene.Carrier));
    EXPECT_TRUE(scene.Simulation().IsPairExcluded(
        scene.Step.GetCharacterMovers().BodyOf(scene.Reader(), scene.Carrier), scene.BodyOf(scene.Body)));
}

TEST(Carry, WhatIsDroppedKeepsItsMotion)
{
    CarryScene scene;
    scene.Carried(10.0f);
    scene.Walk(scene.Carrier, Vec3d(0.0f, 0.0f, -4.0f));
    scene.Tick(60);
    const Vec3d before = scene.Simulation().GetLinearVelocity(scene.BodyOf(scene.Body));
    EXPECT_NEAR(before.Z, -4.0f, 0.1f);
    ASSERT_TRUE(scene.Drop(scene.Carrier).Accepted());
    scene.Tick();
    const Vec3d after = scene.Simulation().GetLinearVelocity(scene.BodyOf(scene.Body));
    EXPECT_LT((after - before - Vec3d(0.0f, -9.81f * CarryScene::kDt, 0.0f)).Magnitude(), 0.01f);
    EXPECT_TRUE(scene.IsOver(scene.Carrier));
    EXPECT_TRUE(scene.Reader().HasComponent<BodyCarry>(scene.Carrier)) << "the component stays, empty";
}

TEST(Carry, AThrowAddsSpeedAlongTheAim)
{
    CarryScene scene;
    scene.Carried(10.0f);
    scene.Look(scene.Carrier, 0.0f, 0.5f);
    scene.Tick(60);
    const Vec3d before = scene.Simulation().GetLinearVelocity(scene.BodyOf(scene.Body));
    ASSERT_TRUE(scene.Drop(scene.Carrier, 8.0f).Accepted());
    const Vec3d thrown = scene.Simulation().GetLinearVelocity(scene.BodyOf(scene.Body)) - before;
    EXPECT_LT((thrown - Vec3d(0.0f, std::sin(0.5f), -std::cos(0.5f)) * 8.0f).Magnitude(), 0.01f);
    scene.Tick(20);
    EXPECT_LT(scene.PoseOf(scene.Body).Position.Z, -3.0f);
}

// The level is a shell of triangles, so what crosses its surface within a tick is through a wall of any thickness.
TEST(Carry, WhatIsFlungStopsAtAWallItCouldCrossInATick)
{
    CollisionShapeCache shapes;
    CarryScene scene;
    scene.Simulation().SetShapeCache(&shapes);
    const std::array wall{ Vec3d(-40.0f, -1.0f, -9.0f), Vec3d(40.0f, -1.0f, -9.0f), Vec3d(40.0f, 40.0f, -9.0f),
                           Vec3d(-40.0f, -1.0f, -9.0f), Vec3d(40.0f, 40.0f, -9.0f), Vec3d(-40.0f, 40.0f, -9.0f) };
    BodyDesc shell;
    shell.MeshShape = shapes.BuildMesh(wall).Shape;
    shell.Motion = BodyMotion::Static;
    shell.Layer = CollisionLayer::Static;
    ASSERT_TRUE(scene.Simulation().AddBody(shell).IsValid());
    scene.Carried(5.0f, 0.15f);
    ASSERT_TRUE(scene.Drop(scene.Carrier, 40.0f).Accepted());
    ASSERT_GT(scene.Simulation().GetLinearVelocity(scene.BodyOf(scene.Body)).Magnitude() * CarryScene::kDt, 0.3f);
    for (int tick = 0; tick < 60; ++tick)
    {
        scene.Tick();
        ASSERT_GT(scene.PoseOf(scene.Body).Position.Z, -9.0f) << tick;
    }
}

// A level is a shell one triangle thick. What slides along one wall of a corner touches the edge where
// the next begins, and that is no seam (docs/physics/rigid-bodies.md, "Crossing the level's seams").
TEST(Carry, WhatSlidesAlongAWallStopsAtTheNextOne)
{
    constexpr float kWall = 4.0f;
    const auto quad = [](std::vector<Vec3d>& out, const Vec3d& a, const Vec3d& b, const Vec3d& c, const Vec3d& d) {
        out.insert(out.end(), { a, b, c, a, c, d });
    };
    std::vector<Vec3d> corner;
    quad(corner, { -20, 0, -kWall }, { kWall, 0, -kWall }, { kWall, 5, -kWall }, { -20, 5, -kWall });
    quad(corner, { kWall, 0, -kWall }, { kWall, 0, 20 }, { kWall, 5, 20 }, { kWall, 5, -kWall });
    struct Look
    {
        float Mass, Half, Rate, Sweep, Lead;
    };
    for (const Look& look : { Look{ 5.0f, 0.15f, 1.0f, 0.4f, 0.8f }, Look{ 5.0f, 0.15f, 6.0f, 1.2f, 0.8f },
                              Look{ 30.0f, 0.25f, 1.0f, 0.4f, 0.35f }, Look{ 80.0f, 0.35f, 2.0f, 1.2f, 0.35f } })
    {
        SCOPED_TRACE(look.Mass);
        CollisionShapeCache shapes;
        CarryScene scene;
        scene.Simulation().SetShapeCache(&shapes);
        BodyDesc shell;
        shell.MeshShape = shapes.BuildMesh(corner).Shape;
        shell.Motion = BodyMotion::Static;
        shell.Layer = CollisionLayer::Static;
        ASSERT_TRUE(scene.Simulation().AddBody(shell).IsValid());
        scene.Carried(look.Mass, look.Half);
        for (int tick = 0; tick < 400; ++tick)
        {
            const float angle = look.Rate * static_cast<float>(tick) * CarryScene::kDt;
            const Vec3d feet = scene.Feet(scene.Carrier);
            const bool isThere = feet.X > kWall - 0.4f || feet.Z < -kWall + 0.4f;
            scene.Walk(scene.Carrier, isThere ? Vec3d::Zero() : Vec3d(2.5f, 0.0f, -2.5f));
            scene.Look(scene.Carrier, -kPi * 0.25f + look.Sweep * std::sin(angle + look.Lead),
                       -0.2f + 0.6f * std::sin(0.7f * angle));
            scene.Tick();
            const Vec3d at = scene.PoseOf(scene.Body).Position;
            ASSERT_LT(at.X, kWall) << tick;
            ASSERT_GT(at.Z, -kWall) << tick;
        }
    }
}

namespace
{
struct Ending
{
    const char* Name;
    std::function<void(CarryScene&)> Cause;
};

void Relocate(CarryScene& scene, EntityId entity)
{
    const RigidRelocation across{ .Mapping = CarryScene::At(Vec3d(0.3f, 0.0f, 0.0f)) };
    EXPECT_EQ(RelocateEntity(scene.Entities(), entity, across).Outcome, RelocationOutcome::Relocated);
}

const Ending kEndings[] = {
    { "CarrierRemoved", [](CarryScene& scene) { scene.Entities().DestroyEntity(scene.Carrier); } },
    { "BodyRemoved", [](CarryScene& scene) { scene.Entities().DestroyEntity(scene.Body); } },
    { "BodyNoLongerDynamic",
      [](CarryScene& scene) { scene.Entities().TryGet<RigidBody>(scene.Body)->Motion = BodyMotion::Kinematic; } },
    { "BodyNoLongerSolid", [](CarryScene& scene) { scene.Entities().RemoveComponent<Collider>(scene.Body); } },
    { "BodyMadeAgain",
      [](CarryScene& scene) {
          const Collider was = *scene.Reader().TryGet<Collider>(scene.Body);
          scene.Entities().RemoveComponent<Collider>(scene.Body);
          scene.Tick();
          scene.Entities().AddComponent<Collider>(scene.Body, was);
      } },
    { "ZoneOfTheBodyLeaves", [](CarryScene& scene) { scene.Sleep(CarryScene::kNextRoom); } },
    { "ZoneOfTheCarrierLeaves", [](CarryScene& scene) { scene.Sleep(CarryScene::kHere); } },
    { "CarrierRelocated", [](CarryScene& scene) { Relocate(scene, scene.Carrier); } },
    { "BodyRelocated", [](CarryScene& scene) { Relocate(scene, scene.Body); } },
};

class CarryEnds : public testing::TestWithParam<Ending>
{
};
} // namespace

TEST_P(CarryEnds, CleanlyAndCanBeginAgain)
{
    CarryScene scene;
    scene.Carrier = scene.Character(Vec3d::Zero());
    scene.Body = scene.Box(Vec3d(0.0f, 0.26f, -1.5f), 10.0f, 0.25f, CarryScene::kNextRoom);
    scene.Tick(2);
    ASSERT_TRUE(scene.Take(scene.Carrier, scene.Body).Accepted());
    scene.Tick(30);
    const PhysicsConstraintId held = scene.Carry.ConstraintOf(scene.Carrier);
    ASSERT_TRUE(scene.Simulation().IsConstraintValid(held));

    GetParam().Cause(scene);
    scene.Tick(2);
    EXPECT_FALSE(scene.Simulation().IsConstraintValid(held));
    EXPECT_EQ(scene.Carry.HeldCount(), 0u);
    const BodyCarry* carry = scene.Reader().TryGet<BodyCarry>(scene.Carrier);
    EXPECT_EQ(carry == nullptr, !scene.Reader().IsAlive(scene.Carrier));
    EXPECT_TRUE(carry == nullptr || carry->Body == PersistableRef{});

    scene.Wake(CarryScene::kHere);
    scene.Wake(CarryScene::kNextRoom);
    if (!scene.Reader().IsAlive(scene.Carrier))
        scene.Carrier = scene.Character(Vec3d::Zero());
    const EntityId next = scene.Box(Vec3d(0.0f, 1.2f, -1.5f), 10.0f);
    scene.Tick(2);
    EXPECT_EQ(scene.Carry.HeldCount(), 0u) << "it does not take the body up by itself";
    EXPECT_TRUE(scene.Take(scene.Carrier, next).Accepted());
    scene.Tick();
    EXPECT_TRUE(scene.IsHeld(scene.Carrier));
}

INSTANTIATE_TEST_SUITE_P(EachWay, CarryEnds, testing::ValuesIn(kEndings),
                         [](const testing::TestParamInfo<Ending>& ending) { return ending.param.Name; });

TEST(Carry, AZoneThatLeavesKeepsNoCarryInItsState)
{
    CarryScene scene;
    scene.Carried(10.0f);
    scene.Sleep(CarryScene::kHere);
    EXPECT_EQ(scene.Reader().TryGet<BodyCarry>(scene.Carrier)->Body, PersistableRef{})
        << "cleared before the zone's state is captured, not at the next tick";
}

TEST(Carry, ASaveTakesItUpAgain)
{
    CarryScene scene;
    scene.Carried(10.0f);
    const PersistentEntityId carrier = scene.Ref(scene.Carrier).Target;
    const PersistentEntityId body = scene.Ref(scene.Body).Target;
    const Vec3d before = scene.PoseOf(scene.Body).Position;
    const std::vector<JsonValue> saved = scene.Save(CarryScene::kHere);
    scene.Unload(CarryScene::kHere);
    scene.Tick();
    ASSERT_EQ(scene.Carry.HeldCount(), 0u);

    scene.Wake(CarryScene::kHere);
    scene.Load(saved, CarryScene::kHere);
    scene.Carrier = scene.Find(carrier);
    scene.Body = scene.Find(body);
    scene.Walks[scene.Carrier] = Vec3d::Zero();
    scene.Entities().AddComponent<MotionRequest>(scene.Carrier, MotionRequest{});
    scene.Entities().AddComponent<SupportState>(scene.Carrier, SupportState{});
    scene.Tick(2);
    ASSERT_TRUE(scene.IsHeld(scene.Carrier));
    EXPECT_EQ(scene.Verbs.Body(scene.Carrier), scene.Body);
    scene.Tick(30);
    EXPECT_LT((scene.PoseOf(scene.Body).Position - before).Magnitude(), 0.03f);
}

// A heap large enough that the backend solves it in parts, by the order of what is in it.
TEST(Carry, TwoCarriersTraceTheSameWhoeverTookFirst)
{
    const auto trace = [](bool firstFirst) {
        CarryScene scene;
        for (int crate = 0; crate < 48; ++crate)
            (void)scene.Box(Vec3d(0.5f * (crate % 6) - 1.25f, 0.25f + 0.5f * (crate / 12), -2.25f - 0.5f * (crate / 6 % 2)),
                            5.0f);
        const EntityId first = scene.Character(Vec3d(-0.6f, 0.0f, 0.0f));
        const EntityId second = scene.Character(Vec3d(0.6f, 0.0f, 0.0f));
        const EntityId bodies[] = { scene.Box(Vec3d(-0.6f, 0.26f, -1.5f), 10.0f),
                                    scene.Box(Vec3d(0.6f, 0.26f, -1.5f), 25.0f) };
        scene.Tick(2);
        EXPECT_TRUE(scene.Take(firstFirst ? first : second, bodies[firstFirst ? 0 : 1]).Accepted());
        EXPECT_TRUE(scene.Take(firstFirst ? second : first, bodies[firstFirst ? 1 : 0]).Accepted());
        std::vector<BodyTransform> poses;
        for (int tick = 0; tick < 180; ++tick)
        {
            // Turned in, so each presses its crate into the other's.
            scene.Look(first, -0.01f * std::min(tick, 50));
            scene.Look(second, 0.01f * std::min(tick, 50));
            scene.Tick();
            for (const EntityId body : bodies)
                poses.push_back(scene.PoseOf(body));
        }
        return poses;
    };
    const std::vector<BodyTransform> once = trace(true);
    for (const std::vector<BodyTransform>& other : { trace(true), trace(false) })
        for (std::size_t i = 0; i < once.size(); ++i)
        {
            ASSERT_EQ(once[i].Position, other[i].Position) << i;
            ASSERT_EQ(once[i].Rotation, other[i].Rotation) << i;
        }
}

namespace
{
// The data of a carry, as a level or a save may state it, whether or not anything took the body.
BodyCarry Asking(CarryScene& scene, EntityId body)
{
    BodyCarry carry{ .Distance = 1.0f,
                     .Frequency = 5.0f,
                     .Damping = 1.0f,
                     .MaxForce = 1500.0f,
                     .MaxTorque = 200.0f,
                     .BreakDistance = 1.0f };
    carry.Body = scene.Ref(body);
    return carry;
}

void SetCarry(CarryScene& scene, EntityId carrier, const BodyCarry& carry)
{
    if (BodyCarry* held = scene.Entities().TryGet<BodyCarry>(carrier))
        *held = carry;
    else
        scene.Entities().AddComponent<BodyCarry>(carrier, carry);
}

bool Asks(CarryScene& scene, EntityId carrier)
{
    const BodyCarry* carry = scene.Reader().TryGet<BodyCarry>(carrier);
    return carry != nullptr && carry->Body != PersistableRef{};
}
} // namespace

TEST(Carry, ACarryNeverMakesAChainOrARing)
{
    CarryScene scene;
    const EntityId carrier = scene.Character(Vec3d::Zero());
    const EntityId first = scene.Box(Vec3d(0.0f, 0.26f, -1.5f), 5.0f);
    const EntityId second = scene.Box(Vec3d(1.0f, 0.26f, -1.5f), 5.0f);
    const EntityId third = scene.Box(Vec3d(-1.0f, 0.26f, -1.5f), 5.0f);
    const EntityId fourth = scene.Box(Vec3d(-2.0f, 0.26f, -1.5f), 5.0f);
    scene.Tick(2);

    ASSERT_TRUE(scene.Take(first, second).Accepted()) << "a body may carry too";
    EXPECT_TRUE(Refused(scene.Take(carrier, first), CarryRefusal::InChain))
        << "a body that carries something is not carried";
    EXPECT_TRUE(Refused(scene.Take(second, first), CarryRefusal::InChain)) << "nor in a ring";

    ASSERT_TRUE(scene.Take(carrier, third).Accepted());
    EXPECT_TRUE(Refused(scene.Take(third, fourth), CarryRefusal::InChain))
        << "what is carried carries nothing";
    EXPECT_EQ(scene.Verbs.Body(carrier), third);
    EXPECT_FALSE(scene.Verbs.Carrying(third));
    scene.Tick(2);
    EXPECT_EQ(scene.Carry.HeldCount(), 2u);
}

TEST(Carry, DataThatMakesAChainOrARingKeepsTheEarlierCarrierAndEndsTheLater)
{
    CarryScene scene;
    const EntityId carrier = scene.Character(Vec3d::Zero());
    const EntityId first = scene.Box(Vec3d(0.0f, 0.26f, -1.5f), 5.0f);
    const EntityId second = scene.Box(Vec3d(1.0f, 0.26f, -1.5f), 5.0f);
    ASSERT_LT(carrier, first);
    ASSERT_LT(first, second);

    // The character carries the first, which carries the second, which carries the first.
    SetCarry(scene, carrier, Asking(scene, first));
    SetCarry(scene, first, Asking(scene, second));
    SetCarry(scene, second, Asking(scene, first));
    scene.Tick(3);
    EXPECT_TRUE(Asks(scene, carrier)) << "the earliest keeps what it named";
    EXPECT_FALSE(Asks(scene, first)) << "a carried body does not carry";
    EXPECT_FALSE(Asks(scene, second));
    EXPECT_EQ(scene.Carry.HeldCount(), 1u);
    EXPECT_TRUE(scene.IsHeld(carrier));
    EXPECT_EQ(scene.Verbs.Body(carrier), first);
    scene.Tick(3);
    EXPECT_EQ(scene.Carry.HeldCount(), 1u) << "and they stay ended";
}

TEST(Carry, ARingOfTwoBodiesKeepsTheEarlierAndEndsTheLater)
{
    CarryScene scene;
    const EntityId first = scene.Box(Vec3d(0.0f, 0.26f, -1.5f), 5.0f);
    const EntityId second = scene.Box(Vec3d(1.0f, 0.26f, -1.5f), 5.0f);
    ASSERT_LT(first, second);
    SetCarry(scene, first, Asking(scene, second));
    SetCarry(scene, second, Asking(scene, first));
    scene.Tick(3);
    EXPECT_TRUE(Asks(scene, first));
    EXPECT_FALSE(Asks(scene, second));
    EXPECT_EQ(scene.Carry.HeldCount(), 1u);
}

TEST(Carry, TwoCarriersNamingOneBodyThroughDataLeaveItToTheEarlier)
{
    CarryScene scene;
    const EntityId first = scene.Character(Vec3d(-0.6f, 0.0f, 0.0f));
    const EntityId second = scene.Character(Vec3d(0.6f, 0.0f, 0.0f));
    const EntityId body = scene.Box(Vec3d(0.0f, 0.26f, -1.5f), 5.0f);
    ASSERT_LT(first, second);
    // Named in the order opposite to the one they are settled in.
    SetCarry(scene, second, Asking(scene, body));
    SetCarry(scene, first, Asking(scene, body));
    scene.Tick(3);
    EXPECT_TRUE(Asks(scene, first));
    EXPECT_FALSE(Asks(scene, second));
    EXPECT_EQ(scene.Carry.HeldCount(), 1u);
    EXPECT_TRUE(scene.IsHeld(first));
    EXPECT_FALSE(scene.IsHeld(second));
}

TEST(Carry, ACarryThatCanNeverBeginEndsOnceAndIsCleared)
{
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const std::pair<const char*, std::function<void(CarryScene&, EntityId, BodyCarry&)>> never[] = {
        { "NotDynamic", [](CarryScene& scene, EntityId body, BodyCarry&) {
              scene.Entities().TryGet<RigidBody>(body)->Motion = BodyMotion::Kinematic; } },
        { "NoFrequency", [](CarryScene&, EntityId, BodyCarry& carry) { carry.Frequency = 0.0f; } },
        { "FrequencyNotANumber", [nan](CarryScene&, EntityId, BodyCarry& carry) { carry.Frequency = nan; } },
        { "DistanceNotANumber", [nan](CarryScene&, EntityId, BodyCarry& carry) { carry.Distance = nan; } },
        { "NegativeLimit", [](CarryScene&, EntityId, BodyCarry& carry) { carry.MaxForce = -1.0f; } },
    };
    for (const auto& [name, spoil] : never)
    {
        CarryScene scene;
        const EntityId carrier = scene.Character(Vec3d::Zero());
        const EntityId body = scene.Box(Vec3d(0.0f, 0.26f, -1.5f), 5.0f);
        BodyCarry carry = Asking(scene, body);
        spoil(scene, body, carry);
        SetCarry(scene, carrier, carry);
        scene.Tick(5);
        EXPECT_FALSE(Asks(scene, carrier)) << name;
        EXPECT_FALSE(scene.Verbs.Carrying(carrier)) << name;
        EXPECT_EQ(scene.Carry.HeldCount(), 0u) << name;
    }
}

TEST(Carry, ACarryGivenAnotherBodyItCanNeverHoldEnds)
{
    CarryScene scene;
    scene.Carried(5.0f);
    const EntityId other = scene.Box(Vec3d(1.5f, 0.26f, -1.5f), 5.0f);
    scene.Tick(2);
    BodyCarry carry = Asking(scene, other);
    carry.Distance = std::numeric_limits<float>::quiet_NaN();
    SetCarry(scene, scene.Carrier, carry);
    scene.Tick(3);
    EXPECT_FALSE(Asks(scene, scene.Carrier));
    EXPECT_EQ(scene.Carry.HeldCount(), 0u);
}

TEST(Carry, ABodyNotHereYetIsWaitedFor)
{
    CarryScene scene;
    const EntityId carrier = scene.Character(Vec3d::Zero());
    const EntityId body = scene.Box(Vec3d(0.0f, 0.26f, -1.5f), 5.0f, 0.25f, CarryScene::kNextRoom);
    scene.Tick(2);
    scene.Sleep(CarryScene::kNextRoom);
    SetCarry(scene, carrier, Asking(scene, body));
    scene.Tick(10);
    EXPECT_TRUE(Asks(scene, carrier)) << "a body in a zone that is away is not a body that cannot be carried";
    EXPECT_EQ(scene.Carry.HeldCount(), 0u);

    scene.Wake(CarryScene::kNextRoom);
    scene.Tick(2);
    EXPECT_TRUE(scene.IsHeld(carrier));
}

TEST(Carry, AMoverMadeAgainIsNeverMetByWhatItsCarrierCarries)
{
    CarryScene scene;
    scene.Carried(10.0f);
    const CharacterMoverPool& movers = scene.Step.GetCharacterMovers();
    const PhysicsBodyId before = movers.BodyOf(scene.Reader(), scene.Carrier);
    ASSERT_TRUE(before.IsValid());
    ASSERT_TRUE(scene.Simulation().IsPairExcluded(before, scene.BodyOf(scene.Body)));

    scene.Step.GetCharacterMovers().EvictAll(scene.Entities());
    scene.Tick();
    const PhysicsBodyId now = movers.BodyOf(scene.Reader(), scene.Carrier);
    ASSERT_TRUE(now.IsValid());
    EXPECT_TRUE(scene.Simulation().IsPairExcluded(now, scene.BodyOf(scene.Body)))
        << "the movement of that very tick passed through it";
    EXPECT_TRUE(scene.IsHeld(scene.Carrier));
}

TEST(Carry, AMoverMadeAgainWhileLettingGoIsStillPartedFromWhatWasCarried)
{
    CarryScene scene;
    scene.Carried(10.0f);
    const CharacterMoverPool& movers = scene.Step.GetCharacterMovers();
    // Let go with the two overlapping, and the mover made again in the same tick.
    scene.Simulation().TeleportBody(scene.BodyOf(scene.Body), scene.Feet(scene.Carrier) + Vec3d(0.2f, 1.0f, 0.0f),
                                    Quatf::Identity());
    const PhysicsBodyId before = movers.BodyOf(scene.Reader(), scene.Carrier);
    ASSERT_TRUE(scene.Simulation().AreWithin(before, scene.BodyOf(scene.Body), 0.0f));
    scene.Entities().TryGet<BodyCarry>(scene.Carrier)->Body = {};
    scene.Step.GetCharacterMovers().EvictAll(scene.Entities());
    scene.Tick();
    const PhysicsBodyId now = movers.BodyOf(scene.Reader(), scene.Carrier);
    ASSERT_TRUE(now.IsValid());
    EXPECT_TRUE(scene.Simulation().IsPairExcluded(now, scene.BodyOf(scene.Body)))
        << "the new body, not the old, is what passes through until they are apart";
    scene.Walk(scene.Carrier, Vec3d(-2.0f, 0.0f, 0.0f));
    scene.Tick(120);
    EXPECT_FALSE(scene.Simulation().IsPairExcluded(movers.BodyOf(scene.Reader(), scene.Carrier),
                                                   scene.BodyOf(scene.Body)));
}

TEST(Carry, TheWorldMayGoWhileItCarries)
{
    {
        CarryScene scene;
        scene.Carried(10.0f);
        scene.Tick(5);
    }
    {
        CarryScene scene;
        scene.Carried(10.0f);
        scene.Entities().DestroyEntity(scene.Carrier);
    }
    SUCCEED() << "nothing was freed twice or after the world went, which a sanitizer would say";
}

TEST(Carry, ATickOfZeroSecondsTakesNothingAndHoldsEverything)
{
    CarryScene scene;
    scene.Carried(10.0f);
    const BodyTransform before = scene.PoseOf(scene.Body);
    scene.TickSeconds = 0.0f;
    scene.Tick(3);
    EXPECT_TRUE(scene.IsHeld(scene.Carrier));
    EXPECT_EQ(scene.PoseOf(scene.Body).Position, before.Position);
    scene.TickSeconds = CarryScene::kDt;
    scene.Look(scene.Carrier, 0.3f);
    scene.Tick(90);
    EXPECT_TRUE(scene.IsHeld(scene.Carrier));
    EXPECT_LT(scene.Off(), 0.03f) << "and it carries on as before";
    EXPECT_TRUE(std::isfinite(scene.PoseOf(scene.Body).Position.X));
}

TEST(Carry, ABodyHeldStillDoesNotFlickerAsleep)
{
    CarryScene scene;
    scene.Carried(10.0f);
    for (int tick = 0; tick < 240; ++tick)
    {
        scene.Tick();
        ASSERT_FALSE(scene.Reader().TryGet<RigidBody>(scene.Body)->Asleep) << tick;
        ASSERT_TRUE(scene.Simulation().IsBodyActive(scene.BodyOf(scene.Body))) << tick;
    }
}
