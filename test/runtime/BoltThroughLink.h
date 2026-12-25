#pragma once

// A bolt launched at a link: the runtime world, physics and the projectile system that
// flies it, with one aperture in a room and one in a hall.

#include "../net/StubPrefabSpawner.h"
#include "LinkedZonesFixture.h"

#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <attributes/AttributeRegistry.h>
#include <attributes/AttributeSet.h>
#include <core/config/EngineConfig.h>
#include <core/console/ConsoleRegistry.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/StoragePartitionSet.h>
#include <effects/EffectRegistry.h>
#include <physics/CollisionShapeCache.h>
#include <physics/LocalCollisionSets.h>
#include <physics/PhysicsWorld.h>
#include <physics/RigidBodyBinding.h>
#include <projectile/Projectile.h>
#include <projectile/ProjectileState.h>
#include <projectile/ProjectileSystem.h>
#include <runtime/RuntimeFrameLoop.h>
#include <time/SimClock.h>
#include <world/relocation/Relocation.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <functional>
#include <vector>

namespace bolt_through_link
{
using namespace linked_zones;

inline constexpr double kDt = 0.1;

inline constexpr ZoneId kRoom{ 0x81 };
inline constexpr ZoneId kHall{ 0x82 };
inline constexpr LinkId kDoor{ 0xe1 };
inline constexpr PersistentEntityId kRoomAperture{ 0x10 };
inline constexpr PersistentEntityId kHallAperture{ 0x20 };

enum class DoorCollision : std::uint8_t
{
    Ignored,
    // The flight meets each door's local collision set as the engine's does.
    Met,
};

struct BoltThroughLink
{
    BoltThroughLink(const Transform3f& roomDoor, const Transform3f& hallDoor, DoorCollision collision,
                    double tickSeconds = kDt, LinkGravity gravity = LinkGravity::Preserved,
                    std::uint32_t directions = DockDirectionBoth)
        : TickSeconds(tickSeconds)
    {
        World& world = Zones.Entities();
        Physics.SetShapeCache(&CollisionShapes);
        Zones.Import(kRoom, ZoneWith({ { kRoomAperture, roomDoor } }));
        Zones.Import(kHall, ZoneWith({ { kHallAperture, hallDoor } }));
        WorldLink door = Link(kDoor, kRoom, kRoomAperture, kHall, kHallAperture, directions);
        door.Gravity = gravity;
        Zones.Author({ door });
        Zones.Resolve();
        EXPECT_EQ(Zones.Links().Active().size(), 1u);

        Attributes = world.HasResource<AttributeRegistry>() ? &world.GetResource<AttributeRegistry>()
                                                            : &world.AddResource<AttributeRegistry>();
        Health = Attributes->RegisterAttribute("Health", 0.0f, 1000.0f, 100.0f);
        EffectRegistry& effects =
            world.HasResource<EffectRegistry>() ? world.GetResource<EffectRegistry>() : world.AddResource<EffectRegistry>();
        EffectDefinition damage{};
        damage.Modifiers = { { Health, ModifierOp::Add, -10.0f } };
        (void)effects.Define("asset://effects/damage.sdata", damage);
        EffectDefinition burn{};
        burn.Modifiers = { { Health, ModifierOp::Add, -3.0f } };
        (void)effects.Define("asset://effects/burn.sdata", burn);

        Logic.Add(PersistentStoragePartition);
        Logic.Add(Zones.PartitionOf(kRoom));
        Logic.Add(Zones.PartitionOf(kHall));
        System = &RegisterProjectileSystem(Schedule, world,
                                           ProjectileSystem::Services{ .Physics = &Physics,
                                                                       .LocalCollision = collision == DoorCollision::Met ? &Sets
                                                                                                                 : nullptr,
                                                                       .Prefabs = &Prefabs,
                                                                       .Console = &Console,
                                                                       .Logging = &Logging });
        Schedule.Init();

        Shooter = world.CreateEntity(PersistentStoragePartition);
        world.AddComponent<LocalTransform>(Shooter, LocalTransform{});
        world.AddComponent<WorldTransform>(Shooter, WorldTransform{});
        Bolt();
    }

    ~BoltThroughLink() { Schedule.Shutdown(); }

    void Bolt(std::function<void(Projectile&)> shape = {})
    {
        Prefab = AssetId{ 0xB0171000ull + ++Shapes };
        Projectile projectile;
        projectile.Speed = 10.0f;
        projectile.Radius = 0.1f;
        projectile.Lifetime = 3.0f;
        projectile.HitEffect = "asset://effects/damage.sdata";
        if (shape)
            shape(projectile);
        Prefabs.Register(Prefab, [projectile](World& world, StoragePartitionId partition) {
            const EntityId root = world.CreateEntity(partition);
            world.AddComponent<LocalTransform>(root, LocalTransform{});
            world.AddComponent<WorldTransform>(root, WorldTransform{});
            world.AddComponent<Projectile>(root, projectile);
            return std::vector<EntityId>{ root };
        });
    }

    EntityId Box(const Vec3d& centre, const Vec3d& half, const Quatf& facing = Quatf::Identity())
    {
        World& world = Zones.Entities();
        const EntityId entity = world.CreateEntity(PersistentStoragePartition);
        const Transform3f pose{ centre, facing, Vec3d::One() };
        world.AddComponent<LocalTransform>(entity, LocalTransform{ pose });
        world.AddComponent<WorldTransform>(entity, WorldTransform{ pose });
        world.AddComponent<AttributeSet>(entity, AttributeSet{});
        (void)world.TryGet<AttributeSet>(entity)->Add(Health, 100.0f);
        BodyDesc body;
        body.Shape = CollisionShape::MakeBox(half);
        body.Position = centre;
        body.Rotation = facing;
        body.Motion = BodyMotion::Static;
        body.Layer = CollisionLayer::Static;
        body.UserData = PackEntity(entity);
        (void)Physics.AddBody(body);
        return entity;
    }

    EntityId Launch(const Vec3d& origin, EntityId instigator = {}, const Vec3d& direction = Vec3d(0.0f, 0.0f, 1.0f))
    {
        return System->Launch(ProjectileLaunch{ .Prefab = Prefab,
                                                .Instigator = instigator.IsValid() ? instigator : Shooter,
                                                .Origin = origin,
                                                .Direction = direction,
                                                .Tick = TickIndex + 1 });
    }

    void Tick()
    {
        ++TickIndex;
        ClearFrameRelocations(Zones.Entities());
        FixedLogicContext fixed{
            .Config = Config,
            .Runtime = Runtime,
            .Time = FixedSimTime{ .DeltaSeconds = TickSeconds, .TickIndex = TickIndex },
            .Entities = Zones.Entities(),
            .Partitions = Logic,
        };
        Schedule.RunFixedLogic(fixed);
    }

    void Ticks(int count)
    {
        for (int i = 0; i < count; ++i)
            Tick();
    }

    World& Entities() { return Zones.Entities(); }
    // At once, with no propagation to wait for.
    void PlaceEntity(EntityId entity, const Transform3f& pose)
    {
        Entities().TryGet<LocalTransform>(entity)->Value = pose;
        Entities().TryGet<WorldTransform>(entity)->Value = pose;
    }
    Vec3d Position(EntityId entity) { return Entities().TryGet<LocalTransform>(entity)->Value.Position; }
    float HealthOf(EntityId entity) { return Entities().TryGet<AttributeSet>(entity)->GetBase(Health); }
    bool Flying(EntityId entity) { return Entities().HasComponent<ProjectileMotion>(entity); }

    void BuildSets()
    {
        Sets.Reconcile(Zones.Links().Active());
        (void)Sets.BuildPending();
        EXPECT_TRUE(Sets.Find({ kDoor, DockSide::A }));
    }

    double TickSeconds;
    LinkedZones Zones;
    EngineConfig Config;
    RuntimeFrameLoop Runtime;
    ConsoleRegistry Console;
    LoggingProvider Logging;
    StoragePartitionSet Logic;
    EngineSchedule Schedule;
    PhysicsWorld Physics;
    CollisionShapeCache CollisionShapes;
    LocalCollisionSets Sets{ Physics, CollisionShapes };
    StubPrefabSpawner Prefabs;
    AttributeRegistry* Attributes = nullptr;
    AttributeId Health;
    ProjectileSystem* System = nullptr;
    EntityId Shooter;
    AssetId Prefab;
    std::uint64_t Shapes = 0;
    std::uint64_t TickIndex = 0;
};
} // namespace bolt_through_link
