#include <gtest/gtest.h>

#include "../support/AngleBetween.h"
#include "../support/TurnedUps.h"
#include "HorrorInputActions.h"
#include "TankSteeringSystem.h"

#include <app/GameContexts.h>
#include <core/config/EngineConfig.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <input/InputActionSource.h>
#include <input/InputActionState.h>
#include <movement/MovementRegistration.h>
#include <movement/MovementTags.h>
#include <movement/components/CharacterMovement.h>
#include <runtime/RuntimeFrameLoop.h>
#include <world/GravityFrame.h>

#include <numbers>
#include <vector>

// Tank controls, on their own: the vertical axis walks along the facing, the
// horizontal axis turns in place, and neither cares where the camera is.
TEST(TankSteering, ForwardWalksAlongTheFacing)
{
    const TankStep step = TankSteer(0.0f, Vec2d{ 0.0f, 1.0f }, 2.0f, 1.0f / 60.0f);
    EXPECT_NEAR(step.Wish.Z, -1.0f, 1e-5f) << "facing yaw zero is -Z";
    EXPECT_NEAR(step.Wish.X, 0.0f, 1e-5f);
    EXPECT_FLOAT_EQ(step.Yaw, 0.0f);
}

TEST(TankSteering, BackWalksBackwards)
{
    const TankStep step = TankSteer(0.0f, Vec2d{ 0.0f, -1.0f }, 2.0f, 1.0f / 60.0f);
    EXPECT_NEAR(step.Wish.Z, 1.0f, 1e-5f);
}

TEST(TankSteering, RightTurnsInPlaceByRateTimesTime)
{
    const TankStep step = TankSteer(0.0f, Vec2d{ 1.0f, 0.0f }, 2.0f, 0.5f);
    EXPECT_NEAR(step.Yaw, -1.0f, 1e-5f) << "a right push is a clockwise turn";
    EXPECT_NEAR(step.Wish.Magnitude(), 0.0f, 1e-5f) << "turning is not walking";
}

TEST(TankSteering, WalkingWhileTurningFollowsTheNewFacing)
{
    const float quarter = std::numbers::pi_v<float> * 0.5f;
    const TankStep step = TankSteer(quarter, Vec2d{ 0.0f, 1.0f }, 2.0f, 0.0f);
    EXPECT_NEAR(step.Wish.X, -1.0f, 1e-5f);
    EXPECT_NEAR(step.Wish.Z, 0.0f, 1e-5f);
}

// The same stick turns and walks someone on a wall as on the floor, in their own axes.
TEST(TankSteering, OnAWallItTurnsAndWalksTheBodyAsOnTheFloor)
{
    struct Steered
    {
        Vec3d Wish;
        Quatf Body;
    };
    const auto steer = [](const Quatf& stands) {
        World world;
        world.RegisterComponent<LocalTransform>();
        world.RegisterComponent<GravityFrame>();
        world.RegisterComponent<InputActionSourceRef>();
        RegisterMovement(world);
        constexpr InputActionId kMove{ 1 };
        world.AddResource<InputActionState>().Configure(1);
        world.SetResource(HorrorInputActions{ .Move = kMove });
        const EntityId body = world.CreateEntity();
        world.AddComponent<LocalTransform>(body, LocalTransform{});
        world.AddComponent<CharacterMovement>(body, CharacterMovement{});
        GameplayTagContainer tags;
        tags.Grant(world.GetResource<MovementTags>().Controlled);
        world.AddComponent<GameplayTagContainer>(body, tags);
        world.AddComponent<InputActionSourceRef>(body, InputActionSourceRef{});
        EXPECT_TRUE(SetGravityAndTurnBody(world, body, stands, { "test" }));

        EngineConfig config;
        RuntimeFrameLoop loop;
        StoragePartitionSet partitions;
        partitions.Add(StoragePartitionId::Default());
        TankSteeringSystem steering;
        for (std::uint64_t tick = 1; tick <= 20; ++tick)
        {
            world.GetResource<InputActionState>().BeginTick(tick)[0] =
                InputActionValue{ 0.7f, 0.9f, InputActionFlags::Held };
            FixedLogicContext context{ .Config = config,
                                       .Runtime = loop,
                                       .Time = FixedSimTime{ .DeltaSeconds = 1.0 / 60.0, .TickIndex = tick },
                                       .Entities = world,
                                       .Partitions = partitions };
            steering.FixedLogic(context);
        }
        return Steered{ std::as_const(world).TryGet<MovementIntent>(body)->WishDir,
                        WorldToFrame(GravityFrameOf(world, body),
                                     std::as_const(world).TryGet<LocalTransform>(body)->Value.Rotation) };
    };
    const Steered floor = steer(Quatf::Identity());
    ASSERT_GT(AngleBetween(floor.Body, Quatf::Identity()), 0.4f);
    ASSERT_GT(floor.Wish.Magnitude(), 0.8f);
    for (const TurnedUp& turn : TurnsOntoAnything())
    {
        const Steered wall = steer(turn.Rotation);
        EXPECT_LT((wall.Wish - floor.Wish).Magnitude(), 1.0e-4f) << turn.Name;
        EXPECT_LT(AngleBetween(wall.Body, floor.Body), 1.0e-4f) << turn.Name;
    }
}
