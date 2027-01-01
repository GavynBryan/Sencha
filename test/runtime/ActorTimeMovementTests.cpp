// A dilated character moves in its own time: one step of scaled time when slowed,
// as many complete steps as its scale rounds up to when hastened, carried by the
// ground at the ground's speed, and stepped exactly once a tick in the schedule.

#include <app/EngineSchedule.h>
#include <core/config/EngineConfig.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <movement/CharacterTickStep.h>
#include <movement/LocomotionMode.h>
#include <movement/MotionComposition.h>
#include <movement/MovementIntent.h>
#include <movement/MovementRegistration.h>
#include <movement/components/CharacterFacts.h>
#include <movement/components/CharacterMovement.h>
#include <movement/components/HeldMotion.h>
#include <movement/components/MotionChannels.h>
#include <abilities/AbilityKit.h>
#include <assets/data/DataAssetCache.h>
#include <movement/components/Footfalls.h>
#include <runtime/RuntimeFrameLoop.h>
#include <time/ActorTime.h>
#include <time/ActorTimeLeases.h>
#include <world/transform/TransformComponents.h>

#include <gtest/gtest.h>

namespace
{
constexpr float kDt = 1.0f / 60.0f;

struct Walkers
{
    World Entities;

    Walkers()
    {
        Entities.RegisterComponent<LocalTransform>();
        RegisterMovement(Entities);
    }

    EntityId Walker()
    {
        const EntityId walker = Entities.CreateEntity();
        Entities.AddComponent<LocalTransform>(walker, LocalTransform{});
        Entities.AddComponent<CharacterMovement>(
            walker, CharacterMovement{ .Mode = Entities.GetResource<LocomotionModeRegistry>().FreeMode() });
        Entities.TryGet<SupportState>(walker)->Kind = SupportKind::Stable;
        return walker;
    }

    void Step(EntityId walker, std::int64_t scaleQ16, float dt = kDt)
    {
        MovementIntent intent;
        intent.WishDir = Vec3d(1.0f, 0.0f, 0.0f);
        StepScaledCharacterTick(Entities, nullptr, walker, intent, 0, dt, scaleQ16);
    }

    Vec3d Position(EntityId walker) { return Entities.TryGet<LocalTransform>(walker)->Value.Position; }
};
}

TEST(ActorTimeMovement, AFastActorMatchesASlowerOneOverEqualActorTime)
{
    Walkers world;
    const EntityId fast = world.Walker();
    const EntityId normal = world.Walker();
    for (int tick = 0; tick < 30; ++tick)
        world.Step(fast, 2 * kActorTimeOne);
    for (int tick = 0; tick < 60; ++tick)
        world.Step(normal, kActorTimeOne);
    EXPECT_EQ(world.Position(fast).X, world.Position(normal).X) << "two substeps of one tick each, exactly";
}

TEST(ActorTimeMovement, AFastActorRunsAsManySubstepsAsItsScaleRoundsUpTo)
{
    Walkers world;
    const EntityId hastened = world.Walker();
    const EntityId reference = world.Walker();
    for (int tick = 0; tick < 30; ++tick)
        world.Step(hastened, kActorTimeOne * 3 / 2);
    for (int step = 0; step < 60; ++step)
        world.Step(reference, kActorTimeOne, kDt * 0.75f);
    EXPECT_EQ(world.Position(hastened).X, world.Position(reference).X) << "1.5 runs two steps of three quarters";
}

TEST(ActorTimeMovement, AJumpIsTheWholeTicksHoweverManyStepsItTookAndNotAStoppedTicks)
{
    Walkers world;
    const EntityId walker = world.Walker();
    world.Entities.AddComponent<Footfalls>(walker, {});
    MovementIntent jump;
    jump.Jump = true;
    StepScaledCharacterTick(world.Entities, nullptr, walker, jump, 0, kDt, 2 * kActorTimeOne);
    EXPECT_TRUE(world.Entities.TryGet<FootfallState>(walker)->Jumped) << "in the first of its two steps";
    world.Step(walker, 0);
    EXPECT_FALSE(world.Entities.TryGet<FootfallState>(walker)->Jumped);
}

TEST(ActorTimeMovement, ASlowedActorCoversItsScaledDistance)
{
    Walkers world;
    const EntityId slowed = world.Walker();
    const EntityId normal = world.Walker();
    for (int tick = 0; tick < 240; ++tick)
    {
        world.Step(slowed, kActorTimeOne / 2);
        world.Step(normal, kActorTimeOne);
    }
    const float before = world.Position(slowed).X;
    const float normalBefore = world.Position(normal).X;
    world.Step(slowed, kActorTimeOne / 2);
    world.Step(normal, kActorTimeOne);
    EXPECT_NEAR(world.Position(slowed).X - before, (world.Position(normal).X - normalBefore) * 0.5f, 1.0e-4f)
        << "at full speed, half the distance a tick";
}

TEST(ActorTimeMovement, ADilatedActorRidesAPlatformAtThePlatformsSpeed)
{
    Walkers world;
    const EntityId rider = world.Walker();
    world.Entities.TryGet<SupportState>(rider)->SurfaceVelocity = Vec3d(0.0f, 0.0f, 2.0f);
    MovementIntent still;
    const auto ride = [&](int ticks) {
        for (int tick = 0; tick < ticks; ++tick)
        {
            world.Entities.TryGet<SupportState>(rider)->Kind = SupportKind::Stable;
            StepScaledCharacterTick(world.Entities, nullptr, rider, still, 0, kDt, kActorTimeOne / 2);
        }
    };
    ride(600);
    const float settled = world.Position(rider).Z;
    ride(10);
    EXPECT_NEAR(world.Position(rider).Z - settled, 2.0f * 10.0f * kDt, 1.0e-4f)
        << "carried at the platform's speed once friction has matched it";
}

TEST(ActorTimeMovement, ACharacterInAGamesOwnModeMovesInItsOwnTime)
{
    Walkers world;
    const EntityId slowed = world.Walker();
    world.Entities.TryGet<CharacterMovement>(slowed)->Mode =
        world.Entities.GetResource<LocomotionModeRegistry>().Register(
            "movement.mode.drift", [](const World&, EntityId, const LocomotionStepInput& input) {
                return LocomotionOutput{ .Velocity = input.Intent.WishDir * 2.0f, .GravityScale = 0.0f };
            });
    world.Entities.TryGet<SupportState>(slowed)->Kind = SupportKind::None;
    for (int tick = 0; tick < 10; ++tick)
        world.Step(slowed, kActorTimeOne / 2);
    EXPECT_NEAR(world.Position(slowed).X, 2.0f * 10.0f * kDt * 0.5f, 1.0e-5f);
}

TEST(ActorTimeMovement, TheScheduleStepsADilatedCharacterExactlyOnceATick)
{
    EngineConfig config;
    RuntimeFrameLoop runtime;
    DataAssetCache dataAssets;
    EngineSchedule schedule;
    World world;
    world.RegisterComponent<LocalTransform>();
    RegisterMovement(world);
    RegisterAbilityKitSystems(schedule);
    RegisterMovementSystems(schedule, dataAssets);
    schedule.Init();
    StoragePartitionSet partitions;
    partitions.Add(StoragePartitionId::Default());

    Walkers reference;
    const EntityId expected = reference.Walker();
    const auto spawn = [&] {
        const EntityId walker = world.CreateEntity();
        world.AddComponent<LocalTransform>(walker, LocalTransform{});
        world.AddComponent<CharacterMovement>(
            walker, CharacterMovement{ .Mode = world.GetResource<LocomotionModeRegistry>().FreeMode() });
        return walker;
    };
    const EntityId slowed = spawn();
    world.AddComponent<ActorTimeLeases>(slowed, ActorTimeLeases{});
    ASSERT_TRUE(AcquireActorTimeLease(*world.TryGet<ActorTimeLeases>(slowed), LeaseOwner{ .Entity = slowed },
                                      kActorTimeOne / 2, 0));
    for (std::uint64_t tick = 0; tick < 20; ++tick)
    {
        world.TryGet<MovementIntent>(slowed)->WishDir = Vec3d(1.0f, 0.0f, 0.0f);
        FixedLogicContext context{ .Config = config, .Runtime = runtime,
                                   .Time = FixedSimTime{ .DeltaSeconds = kDt, .TickIndex = tick },
                                   .Entities = world, .Partitions = partitions };
        schedule.RunFixedLogic(context);
        if (tick >= 1)
        {
            EXPECT_TRUE(world.HasComponent<ActorTimeDilated>(slowed));
        }
        // The reference steps the same kernel from the first dilated tick; before it,
        // the bulk path has no physics to move anything with.
        if (tick == 0)
            continue;
        MovementIntent intent;
        intent.WishDir = Vec3d(1.0f, 0.0f, 0.0f);
        StepScaledCharacterTick(reference.Entities, nullptr, expected, intent, tick, kDt, kActorTimeOne / 2);
    }
    EXPECT_NEAR(world.TryGet<LocalTransform>(slowed)->Value.Position.X, reference.Position(expected).X, 1.0e-5f);

    ReleaseActorTimeLeases(*world.TryGet<ActorTimeLeases>(slowed), LeaseOwner{ .Entity = slowed }, 19);
    FixedLogicContext context{ .Config = config, .Runtime = runtime,
                               .Time = FixedSimTime{ .DeltaSeconds = kDt, .TickIndex = 20 },
                               .Entities = world, .Partitions = partitions };
    schedule.RunFixedLogic(context);
    EXPECT_FALSE(world.HasComponent<ActorTimeDilated>(slowed)) << "back in the bulk path";
}

TEST(ActorTimeMovement, ADilatedStepRecordsWhetherItsPlanarMotionWasOverridden)
{
    Walkers walkers;
    const EntityId walker = walkers.Walker();

    walkers.Step(walker, kActorTimeOne / 2);
    EXPECT_FALSE(std::as_const(walkers.Entities).TryGet<MotionRequest>(walker)->PlanarOverridden);

    const EntityId holder = walkers.Entities.CreateEntity();
    MotionBursts* bursts = walkers.Entities.TryGet<MotionBursts>(walker);
    ASSERT_NE(bursts, nullptr);
    bursts->Slots[0] = MotionBurst{ .Owner = LeaseOwner{ holder, 1 }, .Velocity = Vec3d(0.0f, 0.0f, 4.0f) };
    walkers.Step(walker, kActorTimeOne / 2);
    EXPECT_TRUE(std::as_const(walkers.Entities).TryGet<MotionRequest>(walker)->PlanarOverridden);
}

TEST(ActorTimeMovement, WhatAProducerWritesReachesADilatedCharactersStep)
{
    EngineConfig config;
    RuntimeFrameLoop runtime;
    DataAssetCache dataAssets;
    EngineSchedule schedule;
    World world;
    world.RegisterComponent<LocalTransform>();
    RegisterMovement(world);
    RegisterAbilityKitSystems(schedule);
    RegisterMovementSystems(schedule, dataAssets);
    schedule.Init();
    StoragePartitionSet partitions;
    partitions.Add(StoragePartitionId::Default());

    const EntityId slowed = world.CreateEntity();
    world.AddComponent<LocalTransform>(slowed, LocalTransform{});
    world.AddComponent<CharacterMovement>(
        slowed, CharacterMovement{ .Mode = world.GetResource<LocomotionModeRegistry>().FreeMode() });
    world.AddComponent<ActorTimeLeases>(slowed, ActorTimeLeases{});
    ASSERT_TRUE(AcquireActorTimeLease(*world.TryGet<ActorTimeLeases>(slowed), LeaseOwner{ .Entity = slowed },
                                      kActorTimeOne / 2, 0));
    const auto tick = [&](std::uint64_t index) {
        FixedLogicContext context{ .Config = config, .Runtime = runtime,
                                   .Time = FixedSimTime{ .DeltaSeconds = kDt, .TickIndex = index },
                                   .Entities = world, .Partitions = partitions };
        schedule.RunFixedLogic(context);
    };
    tick(0);
    tick(1);
    ASSERT_TRUE(world.HasComponent<ActorTimeDilated>(slowed));

    // A reaction written before the tick, as a launch is: forced up, and a shove.
    ASSERT_TRUE(ForceSetUpMotionOverride(world, slowed, 8.0f));
    ASSERT_TRUE(AddMotionImpulse(world, slowed, Vec3d(3.0f, 0.0f, 0.0f)));
    tick(2);
    const Vec3d velocity = std::as_const(world).TryGet<MotionRequest>(slowed)->Velocity;
    EXPECT_NEAR(velocity.Y, 8.0f, 1.0e-4f) << "the dilated step dropped a forced write";
    EXPECT_GT(velocity.X, 2.9f) << "the dilated step dropped an impulse";
    EXPECT_FALSE(std::as_const(world).TryGet<MotionAxisOverride>(slowed)->HasUp) << "the mailbox was left full";
}
