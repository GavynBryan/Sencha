// An agent turns its look to where its shot will meet its target, as fast and as exactly as its TargetAim allows.

#include <abilities/AbilityKit.h>
#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <controller/Aim.h>
#include <core/config/EngineConfig.h>
#include <core/logging/LoggingProvider.h>
#include <core/serialization/Serialize.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <gameplay_tags/GameplayTagContainer.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <logic/decision/TargetAimSystem.h>
#include <math/Angle.h>
#include <movement/components/CharacterFacts.h>
#include <navigation/NavTraversal.h>
#include <net/NetSpawnPrefab.h>
#include <perception/PerceptionRegistration.h>
#include <physics/PhysicsRegistration.h>
#include <physics/PhysicsWorld.h>
#include <physics/components/CharacterController.h>
#include <projectile/Projectile.h>
#include <projectile/ProjectileSystem.h>
#include <runtime/RuntimeFrameLoop.h>
#include <world/ComponentRegistrar.h>
#include <world/GravityFrame.h>
#include <world/RuntimeComponentSchema.h>
#include <world/transform/TransformComponents.h>

#include <gtest/gtest.h>

#include <cmath>

namespace
{
    constexpr double kTickSeconds = 1.0 / 60.0;
    constexpr float kProjectileSpeed = 20.0f;
    constexpr float kTargetSpeed = 4.0f;
    constexpr float kAtOnce = 1.0e6f;
    // Its target, before a test moves it.
    const Vec3d kAhead(0.0f, 0.0f, -10.0f);

    // Every prefab is a projectile that flies alike.
    struct OneProjectile final : INetPrefabSpawner
    {
        double GravityScale = 0.0;
        JsonValue Root;

        NetPrefabReadiness Prepare(AssetId) override { return NetPrefabReadiness::Ready; }
        EntityId Instantiate(AssetId, World&, StoragePartitionId) override { return {}; }
        void Despawn(World&, EntityId) override {}
        const JsonValue* RootComponent(AssetId, ComponentTypeId) override
        {
            JsonValue::Object fields;
            fields.emplace_back("speed", JsonValue(static_cast<double>(kProjectileSpeed)));
            fields.emplace_back("gravity_scale", JsonValue(GravityScale));
            Root = JsonValue(std::move(fields));
            return &Root;
        }
    };

    // One that aims at the origin, facing forward and already placed, on open ground, with its target in view.
    struct AimWorld
    {
        World Entities;
        PhysicsWorld Physics;
        LoggingProvider Logging;
        OneProjectile Prefabs;
        EngineSchedule Schedule;
        std::optional<TargetAimSystem> Aiming;
        EntityId Target;
        EntityId Shooter;
        std::uint64_t Tick = 0;

        explicit AimWorld(const TargetAim& aim, double gravityScale = 0.0)
        {
            Prefabs.GravityScale = gravityScale;
            ComponentRegistrar registrar(Entities);
            RegisterEngineComponents(registrar);
            Entities.AddResource<GameplayTagRegistry>();
            BodyDesc ground;
            ground.Shape = CollisionShape::MakeBox(Vec3d(200.0f, 0.5f, 200.0f));
            ground.Position = Vec3d(0.0f, -1.5f, 0.0f);
            ground.Motion = BodyMotion::Static;
            ground.Layer = CollisionLayer::Static;
            (void)Physics.AddBody(ground);

            Target = Entities.CreateEntity();
            Shooter = Entities.CreateEntity();
            TargetAim placed = aim;
            placed.FacedAsPlaced = true;
            Entities.AddComponent(Shooter, placed);
            Entities.AddComponent(Shooter, WorldTransform{});
            ObservationMemory& memory = *Entities.TryGet<ObservationMemory>(Shooter);
            memory.Entries[0] = { .Subject = Target, .Sense = {}, .Position = kAhead, .Confidence = 1.0f, .Tracked = 10.0f };
            memory.Count = 1;
            Entities.TryGet<DecisionAgent>(Shooter)->Target = Target;

            RegisterProjectileSystem(Schedule, Entities, { .Prefabs = &Prefabs, .Logging = &Logging });
            Aiming.emplace(Physics, Schedule, Logging.GetLogger<TargetAimSystem>());
            Aiming->Init();
        }

        ObservationMemoryEntry& Seen() { return Entities.TryGet<ObservationMemory>(Shooter)->Entries[0]; }
        void ForgetTarget() { Entities.TryGet<DecisionAgent>(Shooter)->Target = {}; }
        const LookOrientation& Look() const { return *Entities.TryGet<LookOrientation>(Shooter); }

        void Step()
        {
            EngineConfig config;
            RuntimeFrameLoop runtime;
            StoragePartitionSet partitions;
            partitions.Add(StoragePartitionId::Default());
            FixedLogicContext tick{ .Config = config, .Runtime = runtime,
                                    .Time = { .DeltaSeconds = kTickSeconds, .TickIndex = ++Tick },
                                    .Entities = Entities, .Partitions = partitions };
            Aiming->FixedLogic(tick);
        }
    };

    TargetAim Exact(float lead)
    {
        return { .TurnRate = kAtOnce, .Error = 0.0f, .Lead = lead, .Projectile = "asset://prefabs/any.smap" };
    }
}

TEST(TargetAim, LeadsAMovingTargetByTheFlightOfItsFirstShot)
{
    // Right of forward is negative yaw.
    const float flight = kAhead.Magnitude() / kProjectileSpeed;
    AimWorld leads(Exact(1.0f));
    leads.Seen().Velocity = Vec3d(kTargetSpeed, 0.0f, 0.0f);
    leads.Step();
    EXPECT_NEAR(leads.Look().Yaw, -std::atan2(kTargetSpeed * flight, 10.0f), 1.0e-3f);

    AimWorld follows(Exact(0.0f));
    follows.Seen().Velocity = Vec3d(kTargetSpeed, 0.0f, 0.0f);
    follows.Step();
    EXPECT_NEAR(follows.Look().Yaw, 0.0f, 1.0e-3f) << "one that leads by none aims where the target is";
}

TEST(TargetAim, LeadsByTheTimeItsShotTakesToLeaveAsWell)
{
    TargetAim aim = Exact(1.0f);
    aim.Projectile = {};
    aim.FireDelaySeconds = 0.5f;
    AimWorld world(aim);
    world.Seen().Velocity = Vec3d(kTargetSpeed, 0.0f, 0.0f);
    world.Step();
    EXPECT_NEAR(world.Look().Yaw, -std::atan2(kTargetSpeed * 0.5f, 10.0f), 1.0e-3f);
}

TEST(TargetAim, AimsHigherWithAShotThatFalls)
{
    AimWorld world(Exact(1.0f), 1.0);
    world.Step();
    const float pitch = world.Look().Pitch;
    const float seconds = 10.0f / (kProjectileSpeed * std::cos(pitch));
    const float height = kProjectileSpeed * std::sin(pitch) * seconds - 0.5f * 9.81f * seconds * seconds;
    EXPECT_GT(pitch, 0.05f);
    EXPECT_NEAR(height, 0.0f, 0.01f) << "it comes down where the target is";
}

TEST(TargetAim, TurnsNoFasterThanItsTurnRate)
{
    TargetAim aim = Exact(0.0f);
    aim.TurnRate = ToRadians(90.0f);
    AimWorld world(aim);
    world.Seen().Position = Vec3d(-10.0f, 0.0f, 0.0f);
    world.Step();
    EXPECT_NEAR(world.Look().Yaw, ToRadians(1.5f), 1.0e-4f);
    for (int tick = 0; tick < 60; ++tick)
        world.Step();
    EXPECT_NEAR(world.Look().Yaw, ToRadians(90.0f), 1.0e-3f);
}

TEST(TargetAim, ItsErrorIsGoneOnceItsTargetHasStayedInView)
{
    TargetAim aim = Exact(0.0f);
    aim.Error = ToRadians(5.0f);
    aim.ErrorSettleSeconds = 1.0f;
    AimWorld world(aim);
    const auto offBy = [&](float tracked) {
        world.Seen().Tracked = tracked;
        world.Step();
        return std::hypot(world.Look().Yaw, world.Look().Pitch);
    };
    EXPECT_NEAR(offBy(0.0f), ToRadians(5.0f), 1.0e-3f);
    EXPECT_NEAR(offBy(0.5f), ToRadians(2.5f), 1.0e-3f);
    EXPECT_NEAR(offBy(1.0f), 0.0f, 1.0e-3f);
}

TEST(TargetAim, ItsLookStaysWhereItIsWhileATagHoldsIt)
{
    AimWorld world(Exact(0.0f));
    GameplayTagRegistry& tags = world.Entities.GetResource<GameplayTagRegistry>();
    (void)tags.RegisterTag("test.locked.firing");
    world.Entities.TryGet<TargetAim>(world.Shooter)->HeldBy = tags.FindTag("test.locked");
    GameplayTagContainer held;
    (void)held.SetContribution(tags.FindTag("test.locked.firing"), 1);
    world.Entities.AddComponent(world.Shooter, held);
    world.Seen().Position = Vec3d(-10.0f, 0.0f, 0.0f);
    world.Step();
    EXPECT_EQ(world.Look().Yaw, 0.0f);
    world.Entities.TryGet<GameplayTagContainer>(world.Shooter)->Clear();
    world.Step();
    EXPECT_NEAR(world.Look().Yaw, ToRadians(90.0f), 1.0e-3f);
}

TEST(TargetAim, WithNoTargetLooksTheWayItWasPlacedAndThenTheWayItGoes)
{
    TargetAim aim = Exact(0.0f);
    aim.TurnRate = 0.0f;
    AimWorld world(aim);
    world.ForgetTarget();
    world.Entities.TryGet<TargetAim>(world.Shooter)->FacedAsPlaced = false;
    world.Entities.TryGet<WorldTransform>(world.Shooter)->Value.Rotation =
        Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(40.0f));
    world.Step();
    EXPECT_NEAR(world.Look().Yaw, ToRadians(40.0f), 1.0e-4f);

    world.Entities.TryGet<TargetAim>(world.Shooter)->TurnRate = kAtOnce;
    world.Entities.AddComponent(world.Shooter, KinematicState{ .Velocity = Vec3d(-3.0f, -5.0f, 0.0f) });
    world.Step();
    EXPECT_NEAR(world.Look().Yaw, ToRadians(90.0f), 1.0e-3f);
    EXPECT_NEAR(world.Look().Pitch, 0.0f, 1.0e-4f) << "falling is not looking down";
}

TEST(TargetAim, ACharacterStillInWhatItWasPlacedInIsNotTurnedYet)
{
    AimWorld world(Exact(0.0f));
    world.Entities.TryGet<TargetAim>(world.Shooter)->FacedAsPlaced = false;
    world.Entities.AddComponent(world.Shooter, CharacterController{});
    world.Entities.AddComponent(world.Shooter, Parent{ world.Target });
    world.Seen().Position = Vec3d(-10.0f, 0.0f, 0.0f);
    world.Step();
    EXPECT_EQ(world.Look().Yaw, 0.0f);
    world.Entities.RemoveComponent<Parent>(world.Shooter);
    world.Step();
    EXPECT_NEAR(world.Look().Yaw, ToRadians(90.0f), 1.0e-3f);
}

TEST(TargetAim, OneWhoseGravityIsTurnedAimsAtItsTargetAllTheSame)
{
    for (const double gravityScale : { 0.0, 1.0 })
    {
        SCOPED_TRACE(gravityScale);
        AimWorld world(Exact(1.0f), gravityScale);
        const Quatf onAWall = Quatf::FromAxisAngle(Vec3d(0.0f, 0.0f, 1.0f), ToRadians(-90.0f));
        world.Entities.AddComponent(world.Shooter, GravityFrame{ .Rotation = onAWall });
        world.Seen().Position = Vec3d(2.0f, 3.0f, -9.0f);
        world.Step();
        const Vec3d fired = AimOf(world.Entities, world.Shooter).Direction * kProjectileSpeed;
        const Vec3d pull = onAWall.RotateVector(-Vec3d::Up()) * (9.81f * static_cast<float>(gravityScale));
        const Vec3d level = Vec3d(0.0f, world.Seen().Position.Y, world.Seen().Position.Z);
        const float seconds = level.Magnitude() / Vec3d(0.0f, fired.Y, fired.Z).Magnitude();
        const Vec3d landed = fired * seconds + pull * (0.5f * seconds * seconds);
        EXPECT_NEAR((landed - world.Seen().Position).Magnitude(), 0.0f, 0.02f);
    }
}

TEST(TargetAim, LeadsATargetAlongTheGroundThatTargetStandsOn)
{
    AimWorld world(Exact(1.0f));
    BodyDesc wall;
    wall.Shape = CollisionShape::MakeBox(Vec3d(0.5f, 20.0f, 20.0f));
    wall.Position = Vec3d(-1.5f, 0.0f, -10.0f);
    wall.Motion = BodyMotion::Static;
    wall.Layer = CollisionLayer::Static;
    (void)world.Physics.AddBody(wall);
    const Quatf onAWall = Quatf::FromAxisAngle(Vec3d(0.0f, 0.0f, 1.0f), ToRadians(-90.0f));
    world.Entities.AddComponent(world.Target, GravityFrame{ .Rotation = onAWall });
    world.Seen().Velocity = Vec3d(0.0f, kTargetSpeed, 0.0f);
    world.Step();
    EXPECT_NEAR(world.Look().Pitch, std::atan2(kTargetSpeed * 0.5f, 10.0f), 1.0e-3f) << "it is walking up the wall";
}

TEST(TargetAim, LooksAlongTheLineOfACrossingBeforeItsTarget)
{
    AimWorld world(Exact(1.0f));
    NavAbilityCrossings& crossings = world.Entities.AddResource<NavAbilityCrossings>();
    crossings.Active.push_back({ .Agent = world.Target, .Anchor = Vec3d(10.0f, 0.0f, 0.0f), .Anchored = true });
    crossings.Active.push_back({ .Agent = world.Shooter, .Anchor = Vec3d(-10.0f, 0.0f, 0.0f), .Anchored = false });
    world.Step();
    EXPECT_NEAR(world.Look().Yaw, 0.0f, 1.0e-4f) << "its line is not fixed to anything yet";
    crossings.Active.back().Anchored = true;
    world.Step();
    EXPECT_NEAR(world.Look().Yaw, ToRadians(90.0f), 1.0e-3f);
}

TEST(TargetAim, AGameThatTurnsNoBodiesToTheirLookMayStillAim)
{
    AimWorld world(Exact(1.0f));
    EngineSchedule schedule;
    RegisterPhysics(schedule);
    RegisterPerception(schedule, nullptr);
    RegisterAbilityKitSystems(schedule);
    RegisterTargetAim(schedule, world.Logging);
    schedule.Init();
    EXPECT_NE(schedule.Get<TargetAimSystem>(), nullptr);
    schedule.Shutdown();
}

TEST(TargetAim, TurnsInItsOwnTime)
{
    TargetAim aim = Exact(0.0f);
    aim.TurnRate = ToRadians(90.0f);
    AimWorld world(aim);
    world.Seen().Position = Vec3d(-10.0f, 0.0f, 0.0f);
    world.Entities.AddComponent(world.Shooter, ActorTime{ .ScaleQ16 = 0 });
    world.Step();
    EXPECT_EQ(world.Look().Yaw, 0.0f);
    world.Entities.TryGet<ActorTime>(world.Shooter)->ScaleQ16 = kActorTimeOne / 2;
    world.Step();
    EXPECT_NEAR(world.Look().Yaw, ToRadians(0.75f), 1.0e-4f);
}
