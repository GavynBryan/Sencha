// Gravity has one owner: what a World answers, and that everything stepped in the
// scheduled tick falls by it (docs/physics/rigid-bodies.md, "The world's gravity").

#include <abilities/AbilityKit.h>
#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <assets/data/DataAssetCache.h>
#include <core/config/EngineConfig.h>
#include <ecs/WorldComponentSchema.h>
#include <movement/LocomotionMode.h>
#include <movement/MovementRegistration.h>
#include <movement/components/CharacterFacts.h>
#include <movement/components/CharacterMovement.h>
#include <movement/components/MotionChannels.h>
#include <physics/PhysicsRegistration.h>
#include <physics/PhysicsStepSystem.h>
#include <physics/components/CharacterController.h>
#include <physics/components/Collider.h>
#include <physics/components/RigidBody.h>
#include <runtime/RuntimeFrameLoop.h>
#include <time/ActorTime.h>
#include <time/ActorTimeLeases.h>
#include <world/RuntimeComponentSchema.h>
#include <world/RuntimeWorld.h>
#include <world/WorldGravity.h>
#include <world/transform/TransformComponents.h>

#include <gtest/gtest.h>

#include <optional>
#include <utility>

namespace
{
constexpr int kFallTicks = 20;

// A character, a half-speed character and a ball in empty air, dropped through
// the fixed tick a game registers.
struct Fall
{
    float Character = 0.0f;
    float Dilated = 0.0f;
    float Body = 0.0f;
    Vec3d UpAxis = Vec3d::Zero();
};

Fall FallIn(std::optional<WorldGravity> gravity)
{
    WorldComponentSchema schema;
    RegisterEngineRuntimeComponents(schema);
    schema.Seal();
    RuntimeWorld runtime(schema);
    World& world = runtime.Entities();
    if (gravity)
        world.SetResource(*gravity);
    RegisterMovement(world);

    EngineConfig config;
    RuntimeFrameLoop loop;
    DataAssetCache dataAssets;
    EngineSchedule schedule;
    RegisterPhysics(schedule);
    RegisterAbilityKitSystems(schedule);
    RegisterMovementSystems(schedule, dataAssets);
    schedule.Init();

    const auto spawnAt = [&](float x) {
        const EntityId entity = world.CreateEntity();
        Transform3f pose = Transform3f::Identity();
        pose.Position = Vec3d(x, 100.0f, 0.0f);
        world.AddComponent<LocalTransform>(entity, LocalTransform{ pose });
        world.AddComponent<WorldTransform>(entity, WorldTransform{ pose });
        return entity;
    };
    const auto characterAt = [&](float x) {
        const EntityId entity = spawnAt(x);
        world.AddComponent<CharacterController>(entity, CharacterController{});
        world.AddComponent<CharacterMovement>(
            entity, CharacterMovement{ .Mode = world.GetResource<LocomotionModeRegistry>().FreeMode() });
        return entity;
    };
    const EntityId character = characterAt(0.0f);
    const EntityId dilated = characterAt(10.0f);
    world.AddComponent<ActorTimeLeases>(dilated, ActorTimeLeases{});
    EXPECT_TRUE(AcquireActorTimeLease(*world.TryGet<ActorTimeLeases>(dilated), LeaseOwner{ .Entity = dilated },
                                      kActorTimeOne / 2, 0));
    const EntityId ball = spawnAt(20.0f);
    world.AddComponent<Collider>(ball, Collider{ CollisionShape::MakeSphere(0.5f) });
    world.AddComponent<RigidBody>(ball, RigidBody{ .Motion = BodyMotion::Dynamic });

    for (int tick = 0; tick < kFallTicks; ++tick)
    {
        const FrameZoneView& zones = runtime.BuildFrameView();
        const FixedSimTime time = loop.GetSimulationClock().BeginFixedTick();
        FixedLogicContext logic{ .Config = config, .Runtime = loop, .Time = time, .Entities = world,
                                 .Partitions = zones.Logic };
        schedule.RunFixedLogic(logic);
        PhysicsContext physics{ config, loop, time, world, zones.Physics, &zones.Logic };
        schedule.RunPhysics(physics);
        runtime.EndFrameView();
        loop.GetSimulationClock().EndFixedTick();
    }
    EXPECT_TRUE(world.HasComponent<ActorTimeDilated>(dilated));
    const World& after = world;
    const Fall fall{ .Character = after.TryGet<KinematicState>(character)->Velocity.Y,
                     .Dilated = after.TryGet<KinematicState>(dilated)->Velocity.Y,
                     .Body = after.TryGet<RigidBody>(ball)->LinearVelocity.Y,
                     .UpAxis = after.TryGet<LocomotionOutput>(character)->UpAxis };
    schedule.Shutdown();
    return fall;
}
} // namespace

TEST(WorldGravity, AWorldWithNoneOfItsOwnAnswersWithTheDefault)
{
    World world;
    EXPECT_EQ(WorldGravityOf(world).Strength, WorldGravity{}.Strength);
    EXPECT_EQ(WorldGravityOf(world).Up, Vec3d::Up());
    EXPECT_EQ(WorldGravityOf(world).Acceleration(), Vec3d(0.0f, -WorldGravity{}.Strength, 0.0f));

    world.SetResource(WorldGravity{ .Strength = 3.0f });
    EXPECT_EQ(WorldGravityOf(world).Acceleration(), Vec3d(0.0f, -3.0f, 0.0f));
}

TEST(WorldGravity, ZeroStrengthStillHasAnUp)
{
    World world;
    world.SetResource(WorldGravity{ .Strength = 0.0f });
    EXPECT_EQ(WorldGravityOf(world).Up, Vec3d::Up());
    EXPECT_EQ(WorldGravityOf(world).Acceleration(), Vec3d::Zero());

    const Fall still = FallIn(WorldGravity{ .Strength = 0.0f });
    EXPECT_EQ(still.UpAxis, Vec3d::Up()) << "a character floating still knows its up";
    EXPECT_EQ(still.Character, 0.0f);
    EXPECT_EQ(still.Dilated, 0.0f);
    EXPECT_EQ(still.Body, 0.0f);
}

TEST(WorldGravity, EverythingInAWorldFallsByItsStrength)
{
    const Fall standard = FallIn(std::nullopt);
    const float seconds = static_cast<float>(kFallTicks) / 60.0f;
    EXPECT_NEAR(standard.Character, -WorldGravity{}.Strength * seconds, 1.0e-3f);
    ASSERT_LT(standard.Dilated, -1.0f);
    ASSERT_LT(standard.Body, -1.0f);

    constexpr float kStrength = 3.0f;
    const Fall light = FallIn(WorldGravity{ .Strength = kStrength });
    const float ratio = kStrength / WorldGravity{}.Strength;
    EXPECT_NEAR(light.Character, standard.Character * ratio, 1.0e-4f);
    EXPECT_NEAR(light.Dilated, standard.Dilated * ratio, 1.0e-4f);
    EXPECT_NEAR(light.Body, standard.Body * ratio, 1.0e-4f);
    EXPECT_GT(light.Dilated, light.Character) << "half speed falls slower";
}
