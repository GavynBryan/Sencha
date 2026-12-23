// A character in fluid, run through the real fixed tick (docs/gameplay/movement.md, "Swimming").

#include "../support/SwimScene.h"

#include <movement/CharacterTickStep.h>
#include <movement/SteerAlong.h>
#include <movement/SwimLocomotion.h>
#include <time/ActorTime.h>
#include <time/ActorTimeLeases.h>

#include <world/GravityFrame.h>

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>

namespace
{
constexpr int kSecond = 60;
constexpr float kFloats = SwimTuning{}.FloatImmersion;

MovementIntent Toward(const Vec3d& direction, float rise = 0.0f)
{
    MovementIntent intent;
    intent.WishDir = direction;
    intent.WishRise = rise;
    return intent;
}

MovementIntent Jumping(const Vec3d& direction = Vec3d::Zero())
{
    MovementIntent intent = Toward(direction);
    intent.Jump = true;
    return intent;
}

const Vec3d kAhead(0.0f, 0.0f, -1.0f);
} // namespace

TEST(Swim, SteeringKeepsTheWishLevelAndGivesThePitchToTheRise)
{
    const float up = std::numbers::pi_v<float> / 6.0f;
    MovementIntent intent;
    SteerAlong(intent, AimAngles{ .Yaw = 0.0f, .Pitch = up }, Vec2d(0.0f, 1.0f));
    EXPECT_LT((intent.WishDir - kAhead).Magnitude(), 1.0e-6f);
    EXPECT_NEAR(intent.WishRise, 0.5f, 1.0e-6f);

    SteerAlong(intent, AimAngles{ .Yaw = 0.0f, .Pitch = up }, Vec2d(0.0f, -0.5f));
    EXPECT_NEAR(intent.WishDir.Magnitude(), 0.5f, 1.0e-6f);
    EXPECT_NEAR(intent.WishRise, -0.5f, 1.0e-6f) << "backing away from what is above goes down";

    SteerAlong(intent, AimAngles{ .Yaw = 0.0f, .Pitch = up }, Vec2d(1.0f, 0.0f));
    EXPECT_EQ(intent.WishRise, 0.0f) << "sidestepping stays level";
    SteerAlong(intent, AimAngles{ .Yaw = 0.0f, .Pitch = up }, Vec2d(1.0f, 1.0f));
    EXPECT_NEAR(intent.WishDir.Magnitude(), 1.0f, 1.0e-6f);
    SteerAlong(intent, AimAngles{}, Vec2d(0.0f, 0.0f));
    EXPECT_EQ(intent.WishDir, Vec3d::Zero());
}

TEST(Swim, AWaderWalksSlowerAndDoesNotSwim)
{
    SwimScene scene;
    (void)scene.Pool(0.5f * SwimScene::kHeight);
    (void)scene.Character(Vec3d(0.0f, -0.5f * SwimScene::kHeight, 0.0f));
    scene.Tick(Toward(kAhead), 2 * kSecond);
    EXPECT_FALSE(scene.Swimming());
    EXPECT_EQ(scene.Support(), SupportKind::Stable);
    EXPECT_NEAR(-scene.Velocity().Z, SwimScene::kWalkSpeed * SwimScene::kWadeScale, 0.02f);
}

TEST(Swim, ItSettlesAtItsFloatDepthFromAboveAndBelow)
{
    for (const float under : { SwimTuning{}.EnterImmersion + 0.01f, 0.95f })
    {
        SCOPED_TRACE(under);
        SwimScene scene;
        (void)scene.Pool(10.0f);
        (void)scene.Character(Vec3d(0.0f, -under * SwimScene::kHeight, 0.0f));
        int changes = 0;
        bool swimming = scene.Swimming();
        for (int tick = 0; tick < 15 * kSecond; ++tick)
        {
            scene.Tick();
            changes += scene.Swimming() != swimming;
            swimming = scene.Swimming();
        }
        EXPECT_EQ(changes, 1) << "a body that bobs up stays in the mode";
        EXPECT_TRUE(swimming);
        EXPECT_NEAR(scene.Under(), kFloats, 0.01f);
        EXPECT_LT(scene.Velocity().Magnitude(), 0.02f);
    }
}

TEST(Swim, WhollyUnderItStaysWhereItStopped)
{
    SwimScene scene;
    (void)scene.Pool(10.0f);
    (void)scene.Character(Vec3d(0.0f, -4.0f, 0.0f));
    scene.Tick(Toward(kAhead, 0.5f), kSecond / 2);
    scene.Tick({}, 4 * kSecond);
    const float stopped = scene.Feet().Y;
    EXPECT_LT(stopped, -SwimScene::kHeight);
    EXPECT_LT(scene.Velocity().Magnitude(), 0.01f);
    scene.Tick({}, 10 * kSecond);
    EXPECT_NEAR(scene.Feet().Y, stopped, 0.01f);
}

// As it stands: docs/deferred.md, "Swimming on a wall".
TEST(Swim, SomeoneStandingOnAWallFloatsAlongTheirOwnUpAndNotTheWaters)
{
    SwimScene scene;
    (void)scene.Pool(12.0f);
    const EntityId swimmer = scene.Character(Vec3d(0.0f, -6.0f, 0.0f));
    ASSERT_TRUE(SetGravityFrame(scene.Entities, swimmer, Quatf::FromPitchYawRollDegrees(Vec3d(0.0f, 0.0f, -90.0f)), { "test" }));
    const Vec3d from = std::as_const(scene.Entities).TryGet<LocalTransform>(swimmer)->Value.Position;
    scene.Tick({ .Jump = true }, 60);
    const Vec3d moved = std::as_const(scene.Entities).TryGet<LocalTransform>(swimmer)->Value.Position - from;
    EXPECT_GT(moved.X, 1.0f);
    EXPECT_NEAR(moved.Y, 0.0f, 0.01f);
}

TEST(Swim, OneThatFloatsDeeperThanItIsTallSinks)
{
    CompiledMovementProfile heavy = SwimScene::Swims();
    heavy.Swim->FloatImmersion = 1.2f;
    SwimScene scene;
    (void)scene.Pool(10.0f);
    (void)scene.Character(Vec3d(0.0f, -1.6f, 0.0f), heavy);
    scene.Tick({}, 15 * kSecond);
    EXPECT_NEAR(scene.Feet().Y, -10.0f, 0.05f);
}

TEST(Swim, ItGoesWhereItLooks)
{
    const auto after = [](const MovementIntent& intent) {
        SwimScene scene;
        (void)scene.Pool(40.0f);
        (void)scene.Character(Vec3d(0.0f, -20.0f, 0.0f));
        scene.Tick(intent, 2 * kSecond);
        return scene.Velocity();
    };
    for (const float rise : { -1.0f, -0.6f, 0.0f, 0.6f })
    {
        SCOPED_TRACE(rise);
        const Vec3d going = after(Toward(kAhead, rise));
        const Vec3d looking(0.0f, rise, -std::sqrt(1.0f - rise * rise));
        EXPECT_GT(going.Dot(looking), 0.9f * SwimScene::kSwimSpeed);
        EXPECT_LT((going - looking * going.Dot(looking)).Magnitude(), 0.05f);
    }

    EXPECT_GT(after(Jumping()).Y, 0.8f * SwimScene::kSwimSpeed) << "a held jump rises";
    MovementIntent lookingDown = Jumping(kAhead);
    lookingDown.WishRise = -0.9f;
    EXPECT_GT(after(lookingDown).Y, 0.5f * SwimScene::kSwimSpeed) << "whichever way it looks";
}

TEST(Swim, AHeldJumpDoesNotLiftItOutOfOpenFluid)
{
    SwimScene scene;
    (void)scene.Pool(10.0f);
    (void)scene.Character(Vec3d(0.0f, -1.6f, 0.0f));
    for (int tick = 0; tick < 5 * kSecond; ++tick)
    {
        scene.Tick(Jumping(kAhead));
        if (tick > kSecond)
        {
            ASSERT_TRUE(scene.Swimming()) << tick;
            ASSERT_NEAR(scene.Under(), kFloats, 0.1f) << tick;
        }
    }
}

TEST(Swim, AHeldJumpClimbsOutOntoALowLedgeAndNotAHighOne)
{
    const auto climbs = [](float ledge, bool jump) {
        SwimScene scene;
        (void)scene.Pool(10.0f);
        (void)scene.Solid(Vec3d(0.0f, ledge - 2.0f, -6.0f), Vec3d(4.0f, 2.0f, 4.0f));
        (void)scene.Character(Vec3d(0.0f, -kFloats * SwimScene::kHeight, 0.0f));
        for (int tick = 0; tick < 4 * kSecond; ++tick)
        {
            scene.Tick(jump ? Jumping(kAhead) : Toward(kAhead));
            if (scene.Support() == SupportKind::Stable && std::abs(scene.Feet().Y - ledge) < 0.05f)
                return true;
        }
        return false;
    };
    EXPECT_TRUE(climbs(0.0f, true));
    EXPECT_TRUE(climbs(0.25f, true));
    EXPECT_FALSE(climbs(0.25f, false)) << "it stays in until it asks to leave";
    EXPECT_FALSE(climbs(1.5f, true));
}

TEST(Swim, ItWalksOutUpASlope)
{
    SwimScene scene;
    (void)scene.Pool(3.0f);
    // Steps no higher than a walker takes, from the bottom to above the surface.
    for (int step = 0; step < 12; ++step)
    {
        const float height = 0.25f * static_cast<float>(step + 1);
        (void)scene.Solid(Vec3d(0.0f, -3.0f + 0.5f * height, -4.0f - static_cast<float>(step)),
                          Vec3d(4.0f, 0.5f * height, 0.5f));
    }
    (void)scene.Character(Vec3d(0.0f, -1.6f, 0.0f));
    scene.Tick(Toward(kAhead), 2 * kSecond);
    EXPECT_TRUE(scene.Swimming());
    for (int tick = 0; tick < 10 * kSecond && scene.Feet().Z > -14.5f; ++tick)
        scene.Tick(Toward(kAhead));
    EXPECT_FALSE(scene.Swimming());
    EXPECT_EQ(scene.Support(), SupportKind::Stable);
    EXPECT_LT(scene.Under(), 0.1f);
}

TEST(Swim, TheFlowCarriesASwimmerAndLeavesAWaderStanding)
{
    const Vec3d flow(1.5f, 0.0f, 0.0f);
    SwimScene deep;
    (void)deep.Pool(10.0f, flow);
    (void)deep.Character(Vec3d(0.0f, -1.6f, 0.0f));
    deep.Tick({}, 4 * kSecond);
    EXPECT_NEAR(deep.Velocity().X, flow.X, 0.02f);
    deep.Tick(Toward(kAhead), 2 * kSecond);
    EXPECT_NEAR(deep.Velocity().X, flow.X, 0.02f) << "it swims across the stream, not against it";

    SwimScene shallow;
    (void)shallow.Pool(0.5f * SwimScene::kHeight, flow);
    (void)shallow.Character(Vec3d(0.0f, -0.5f * SwimScene::kHeight, 0.0f));
    shallow.Tick({}, kSecond);
    EXPECT_NEAR(shallow.Velocity().X, 0.0f, 1.0e-3f);
}

TEST(Swim, AProfileThatSaysNothingOfSwimmingWalksOnTheBottom)
{
    CompiledMovementProfile walks = SwimScene::Swims();
    walks.Swim.reset();
    SwimScene scene;
    (void)scene.Pool(5.0f);
    (void)scene.Character(Vec3d(0.0f, -4.0f, 0.0f), walks);
    scene.Tick({}, 2 * kSecond);
    EXPECT_FALSE(scene.Swimming());
    EXPECT_EQ(scene.Support(), SupportKind::Stable);
    EXPECT_NEAR(scene.Feet().Y, -5.0f, 0.05f);
}

TEST(Swim, ACharacterWithoutImmersionNeverMeetsTheFluid)
{
    SwimScene scene;
    (void)scene.Pool(5.0f);
    const EntityId character = scene.Character(Vec3d(0.0f, -4.0f, 0.0f));
    scene.Entities.RemoveComponent<Immersion>(character);
    scene.Tick({}, 2 * kSecond);
    EXPECT_FALSE(scene.Swimming());
    EXPECT_NEAR(scene.Feet().Y, -5.0f, 0.05f);
}

TEST(Swim, TheTagsSayWhetherItIsInFluidAndWhollyUnder)
{
    SwimScene scene;
    (void)scene.Pool(10.0f);
    (void)scene.Character(Vec3d(0.0f, 1.0f, 0.0f));
    const MovementTags& tags = scene.Reader().GetResource<MovementTags>();
    scene.Tick();
    EXPECT_FALSE(scene.Tagged(tags.InFluid));
    scene.Tick({}, 2 * kSecond);
    EXPECT_TRUE(scene.Tagged(tags.Submerged)) << "its fall carries it under";
    scene.Tick(Jumping(), 4 * kSecond);
    EXPECT_TRUE(scene.Tagged(tags.InFluid));
    EXPECT_FALSE(scene.Tagged(tags.Submerged)) << "it floats with its head out";
    scene.Tick(Toward(kAhead, -1.0f), 2 * kSecond);
    EXPECT_TRUE(scene.Tagged(tags.Submerged));
    EXPECT_TRUE(scene.Tagged(tags.InFluid));
}

// A dilated character is stepped outside the schedule, whose systems chose its mode already.
TEST(Swim, AStepOutsideTheScheduleGoesWhereTheScheduledOneDoes)
{
    const auto swim = [](bool scheduled) {
        SwimScene scene;
        (void)scene.Pool(10.0f);
        (void)scene.Character(Vec3d(0.0f, 0.5f, 0.0f));
        scene.Tick();
        for (int tick = 0; tick < 4 * kSecond; ++tick)
        {
            const MovementIntent intent = Toward(kAhead, tick < kSecond ? -1.0f : 1.0f);
            if (scheduled)
                scene.Tick(intent);
            else
                StepScaledCharacterTick(scene.Entities, &scene.Movers(), scene.Pawn, intent,
                                        static_cast<std::uint64_t>(tick), SwimScene::kDt, kActorTimeOne);
        }
        EXPECT_TRUE(scene.Swimming());
        return scene.Feet();
    };
    EXPECT_EQ(swim(true), swim(false));
}

TEST(Swim, ItBeginsDeeperThanItStops)
{
    SwimScene scene;
    (void)scene.Pool(0.5f);
    (void)scene.Character(Vec3d::Zero());
    scene.Tick();
    const LocomotionModeId walking = scene.Modes().FreeMode();
    const LocomotionModeId swimming = scene.Modes().SwimMode();
    const auto chosen = [&](LocomotionModeId from, float fraction) {
        scene.Entities.TryGet<CharacterMovement>(scene.Pawn)->Mode = from;
        scene.Entities.TryGet<Immersion>(scene.Pawn)->Fraction = fraction;
        return SwimModeFor(scene.Entities, scene.Pawn);
    };
    const SwimTuning tuning;
    const float between = 0.5f * (tuning.EnterImmersion + tuning.LeaveImmersion);
    for (const LocomotionModeId from : { walking, swimming })
    {
        EXPECT_EQ(chosen(from, tuning.EnterImmersion), swimming);
        EXPECT_EQ(chosen(from, between), from) << "either is kept between the two";
        EXPECT_EQ(chosen(from, tuning.LeaveImmersion - 0.01f), walking);
    }
    const LocomotionModeId other = scene.Entities.GetResource<LocomotionModeRegistry>().Register(
        "movement.mode.other", &StepSwimLocomotion);
    EXPECT_EQ(chosen(other, 1.0f), other) << "any other mode is its own";
}

TEST(Swim, ASlowedSwimmerDriftsAsFastAsTheStream)
{
    const Vec3d flow(1.5f, 0.0f, 0.0f);
    SwimScene scene;
    (void)scene.Pool(10.0f, flow);
    const EntityId slowed = scene.Character(Vec3d(0.0f, -1.6f, 0.0f));
    scene.Entities.AddComponent<ActorTimeLeases>(slowed, ActorTimeLeases{});
    ASSERT_TRUE(AcquireActorTimeLease(*scene.Entities.TryGet<ActorTimeLeases>(slowed), LeaseOwner{ .Entity = slowed },
                                      kActorTimeOne / 2, 0));
    scene.Tick({}, 6 * kSecond);
    ASSERT_TRUE(scene.Entities.HasComponent<ActorTimeDilated>(slowed));
    EXPECT_TRUE(scene.Swimming());
    const float from = scene.Feet().X;
    scene.Tick({}, kSecond);
    EXPECT_NEAR(scene.Feet().X - from, flow.X, 0.02f);
}
