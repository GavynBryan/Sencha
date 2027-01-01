#pragma once

// A character and a kinematic platform under it, through the real fixed tick.

#include <abilities/AbilityKit.h>
#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <assets/data/DataAssetCache.h>
#include <core/config/EngineConfig.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <movement/LocomotionMode.h>
#include <movement/MovementRegistration.h>
#include <movement/components/CharacterFacts.h>
#include <movement/components/CharacterMovement.h>
#include <physics/PhysicsRegistration.h>
#include <physics/components/CharacterController.h>
#include <physics/components/Collider.h>
#include <physics/components/RigidBody.h>
#include <runtime/RuntimeFrameLoop.h>
#include <spline/Spline.h>
#include <spline/SplineFollowSystem.h>
#include <spline/SplineFollower.h>
#include <spline/SplineRegistration.h>
#include <spline/SplineStops.h>
#include <world/relocation/RelocationSerial.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/TransformHistory.h>
#include <world/transform/DerivedTransform.h>
#include <world/transform/TransformPropagation.h>

inline constexpr double kRideTickSeconds = 1.0 / 60.0;

struct PlatformRide
{
    static constexpr float CapsuleCentre = 0.95f;

    EngineConfig Config;
    RuntimeFrameLoop Runtime;
    DataAssetCache DataAssets;
    EngineSchedule Schedule;
    World Entities;
    StoragePartitionSet Partitions;
    std::uint64_t TickIndex = 0;

    PlatformRide()
    {
        ComponentStorageTraits<LocalTransform>::Register(Entities);
        Entities.RegisterComponent<Parent>();
        Entities.RegisterComponent<WorldTransformHistory>();
        Entities.RegisterComponent<RelocationSerial>();
        RegisterPhysicsComponents(Entities);
        Entities.RegisterComponent<Spline>();
        Entities.RegisterComponent<SplineStops>();
        Entities.RegisterComponent<SplineFollower>();
        RegisterSplineRelocation(Entities);
        RegisterMovement(Entities);
        RegisterPhysics(Schedule);
        RegisterAbilityKitSystems(Schedule);
        RegisterMovementSystems(Schedule, DataAssets);
        Schedule.Register<SplineFollowSystem>();
        Schedule.Init();
        Partitions.Add(StoragePartitionId::Default());
    }

    ~PlatformRide() { Schedule.Shutdown(); }

    EntityId Platform(const Transform3f& pose)
    {
        const EntityId platform = Entities.CreateEntity();
        Entities.AddComponent<LocalTransform>(platform, LocalTransform{ pose });
        Entities.AddComponent<WorldTransform>(platform, WorldTransform{ pose });
        Entities.AddComponent<RelocationSerial>(platform, {});
        Entities.AddComponent<Collider>(platform, Collider{ CollisionShape::MakeBox(Vec3d(4.0f, 0.25f, 4.0f)) });
        Entities.AddComponent<RigidBody>(platform, RigidBody{ .Motion = BodyMotion::Kinematic });
        return platform;
    }

    EntityId Character(const Vec3d& feet)
    {
        const EntityId character = Entities.CreateEntity();
        const Transform3f pose{ feet + Vec3d(0.0f, CapsuleCentre, 0.0f), Quatf::Identity(), Vec3d::One() };
        Entities.AddComponent<LocalTransform>(character, LocalTransform{ pose });
        Entities.AddComponent<WorldTransform>(character, WorldTransform{ pose });
        Entities.AddComponent<CharacterController>(character, CharacterController{});
        Entities.AddComponent<CharacterMovement>(
            character, CharacterMovement{ .Mode = Entities.GetResource<LocomotionModeRegistry>().FreeMode() });
        return character;
    }

    // As game logic moves a platform: a new transform each tick, before physics.
    void Tick(EntityId platform, const Transform3f& pose)
    {
        Entities.TryGet<LocalTransform>(platform)->Value = pose;
        Tick();
    }

    void Tick()
    {
        const FixedSimTime time{ .DeltaSeconds = kRideTickSeconds, .TickIndex = TickIndex++ };
        FixedLogicContext logic{ .Config = Config, .Runtime = Runtime, .Time = time, .Entities = Entities,
                                 .Partitions = Partitions };
        Schedule.RunFixedLogic(logic);
        PhysicsContext physics{ Config, Runtime, time, Entities, Partitions, &Partitions };
        Schedule.RunPhysics(physics);
        PropagateTransforms(Entities, Partitions, TransformPropagationDomain::Simulation);
        CaptureWorldTransformHistory(Entities, Partitions, false);
    }

    Vec3d Feet(EntityId character) const
    {
        return Entities.TryGet<LocalTransform>(character)->Value.Position - Vec3d(0.0f, CapsuleCentre, 0.0f);
    }

    const SupportState& Support(EntityId character) const { return *Entities.TryGet<SupportState>(character); }
};
