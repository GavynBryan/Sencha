#pragma once

#include <abilities/AbilityKit.h>
#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <assets/data/DataAssetCache.h>
#include <core/config/EngineConfig.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <ecs/WorldComponentSchema.h>
#include <gameplay_tags/GameplayTagContainer.h>
#include <movement/LocomotionMode.h>
#include <movement/MovementIntent.h>
#include <movement/MovementProfileData.h>
#include <movement/MovementRegistration.h>
#include <movement/MovementTags.h>
#include <movement/components/CharacterFacts.h>
#include <movement/components/CharacterMovement.h>
#include <movement/components/MovementTuning.h>
#include <net/ReplicationLayout.h>
#include <physics/PhysicsRegistration.h>
#include <physics/PhysicsStepSystem.h>
#include <physics/components/CharacterController.h>
#include <physics/components/Collider.h>
#include <physics/components/FluidVolume.h>
#include <runtime/RuntimeFrameLoop.h>
#include <world/ComponentRegistrar.h>
#include <world/RuntimeComponentSchema.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/TransformPropagation.h>

#include <cstdint>
#include <memory>

// A character that can swim and the fluid it meets, run through the real fixed tick.
// The surface of every pool is at height zero.
class SwimScene
{
public:
    static constexpr float kDt = 1.0f / 60.0f;
    static constexpr float kHeight = 1.8f;
    static constexpr float kSwimSpeed = 3.0f;
    static constexpr float kWalkSpeed = 4.0f;
    static constexpr float kWadeScale = 0.5f;

    SwimScene()
    {
        ComponentRegistrar registrar(&Schema, nullptr, &Layout);
        RegisterEngineComponents(registrar);
        Schema.Seal();
        Layout.Seal();
        Schema.Apply(Entities);
        RegisterMovement(Entities);
        RegisterPhysics(Schedule);
        RegisterAbilityKitSystems(Schedule);
        RegisterMovementSystems(Schedule, DataAssets);
        Schedule.Init();
        Partitions.Add(StoragePartitionId::Default());
    }

    ~SwimScene() { Schedule.Shutdown(); }

    // Walks at half speed where it is half under, and swims.
    static CompiledMovementProfile Swims()
    {
        CompiledMovementProfile profile;
        MovementProfileLayer walking;
        walking.Set.MaxSpeed = kWalkSpeed;
        walking.Set.GravityScale = 2.0f;
        MovementProfileLayer wading;
        wading.When.ImmersionAtLeast = 0.4f;
        wading.Scale.MaxSpeed = kWadeScale;
        profile.Layers = { walking, wading };
        MovementProfileLayer swimming;
        swimming.Set.MaxSpeed = kSwimSpeed;
        swimming.Set.Acceleration = 8.0f;
        swimming.Set.Drag = 3.0f;
        MovementModeProfile swim;
        swim.Mode = "movement.mode.swim";
        swim.Layers = { swimming };
        profile.Modes = { swim };
        profile.Swim = SwimTuning{};
        return profile;
    }

    EntityId Solid(const Vec3d& centre, const Vec3d& halfExtents)
    {
        const EntityId solid = Place(centre);
        Entities.AddComponent<Collider>(solid, Collider{ .Shape = CollisionShape::MakeBox(halfExtents) });
        return solid;
    }

    // Fluid `depth` deep over a solid floor, reaching `half` metres each way.
    EntityId Pool(float depth, const Vec3d& flow = Vec3d::Zero(), float half = 20.0f)
    {
        (void)Solid(Vec3d(0.0f, -depth - 0.5f, 0.0f), Vec3d(half + 5.0f, 0.5f, half + 5.0f));
        const EntityId pool = Place(Vec3d(0.0f, -0.5f * depth, 0.0f));
        Entities.AddComponent<Collider>(
            pool, Collider{ .Shape = CollisionShape::MakeBox(Vec3d(half, 0.5f * depth, half)), .IsTrigger = true });
        Entities.AddComponent<FluidVolume>(pool, FluidVolume{ .Flow = flow });
        return pool;
    }

    // The character the rest of the scene speaks of, its feet at `feet`.
    EntityId Character(const Vec3d& feet, const CompiledMovementProfile& profile = Swims())
    {
        Pawn = Place(feet + Vec3d(0.0f, 0.5f * kHeight, 0.0f));
        Entities.AddComponent<CharacterController>(Pawn, CharacterController{ .Height = kHeight });
        Entities.AddComponent<CharacterMovement>(Pawn, CharacterMovement{ .Mode = Modes().FreeMode() });
        Entities.AddComponent<MovementTuningSource>(
            Pawn, MovementTuningSource{ MovementProfileHandle{ DataAssets.Register(
                      "test/swims", "movement.profile", std::make_shared<CompiledMovementProfile>(profile)) } });
        Entities.AddComponent<GameplayTagContainer>(Pawn, GameplayTagContainer{});
        Entities.AddComponent<Immersion>(Pawn, Immersion{});
        return Pawn;
    }

    void Tick(const MovementIntent& intent = {}, int ticks = 1)
    {
        for (int tick = 0; tick < ticks; ++tick)
        {
            *Entities.TryGet<MovementIntent>(Pawn) = intent;
            const FixedSimTime time{ .DeltaSeconds = kDt, .TickIndex = TickIndex++ };
            FixedLogicContext logic{ .Config = Config, .Runtime = Runtime, .Time = time, .Entities = Entities,
                                     .Partitions = Partitions };
            Schedule.RunFixedLogic(logic);
            PhysicsContext physics{ Config, Runtime, time, Entities, Partitions, &Partitions };
            Schedule.RunPhysics(physics);
            PropagateTransforms(Entities, Partitions, TransformPropagationDomain::Simulation);
        }
    }

    const World& Reader() const { return Entities; }
    const LocomotionModeRegistry& Modes() const { return Reader().GetResource<LocomotionModeRegistry>(); }
    CharacterMoverPool& Movers() { return Schedule.Get<PhysicsStepSystem>()->GetCharacterMovers(); }
    Vec3d Feet() const { return Reader().TryGet<LocalTransform>(Pawn)->Value.Position - Vec3d(0.0f, 0.5f * kHeight, 0.0f); }
    // How much of the character is under, where it is now rather than where its last step began.
    float Under() const { return -Feet().Y / kHeight; }
    Vec3d Velocity() const { return Reader().TryGet<KinematicState>(Pawn)->Velocity; }
    SupportKind Support() const { return Reader().TryGet<SupportState>(Pawn)->Kind; }
    bool Swimming() const { return Reader().TryGet<CharacterMovement>(Pawn)->Mode == Modes().SwimMode(); }
    bool Tagged(GameplayTagId tag) const { return Reader().TryGet<GameplayTagContainer>(Pawn)->HasExact(tag); }

    WorldComponentSchema Schema;
    ReplicationLayout Layout;
    // Outlives the world, whose binding cache holds leases into it.
    DataAssetCache DataAssets;
    World Entities;
    EntityId Pawn;

private:
    EntityId Place(const Vec3d& position)
    {
        const Transform3f pose{ position, Quatf::Identity(), Vec3d::One() };
        const EntityId entity = Entities.CreateEntity();
        Entities.AddComponent<LocalTransform>(entity, LocalTransform{ pose });
        Entities.AddComponent<WorldTransform>(entity, WorldTransform{ pose });
        return entity;
    }

    EngineConfig Config;
    RuntimeFrameLoop Runtime;
    EngineSchedule Schedule;
    StoragePartitionSet Partitions;
    std::uint64_t TickIndex = 0;
};
