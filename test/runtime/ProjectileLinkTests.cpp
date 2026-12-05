// A projectile flying into the front of a linked aperture: it is relocated through
// the link on the tick it crosses, its velocity turned with it, and it strikes and
// splashes what is in front of the other aperture.

#include <gtest/gtest.h>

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
#include <physics/PhysicsWorld.h>
#include <physics/RigidBodyBinding.h>
#include <projectile/Projectile.h>
#include <projectile/ProjectileState.h>
#include <projectile/ProjectileSystem.h>
#include <runtime/RuntimeFrameLoop.h>
#include <time/SimClock.h>
#include <world/relocation/Relocation.h>
#include <world/relocation/RelocationSerial.h>

#include <functional>

using namespace linked_zones;

namespace
{
constexpr double kDt = 0.1;
constexpr ZoneId kRoom{ 0x81 };
constexpr ZoneId kHall{ 0x82 };
constexpr LinkId kDoor{ 0xe1 };
constexpr PersistentEntityId kRoomAperture{ 0x10 };
constexpr PersistentEntityId kHallAperture{ 0x20 };

// The room's aperture stands at the origin facing -Z, a wall 2.5 m behind it; the
// hall's stands at x = 40 facing -X, a target 4.5 m in front of it. A bolt fired
// along +Z from in front of the room's aperture flies 1 m a tick.
class ProjectileThroughLinkTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        World& world = Zones.Entities();
        Zones.Import(kRoom, ZoneWith({ { kRoomAperture, At(Vec3d(0.0f, 1.0f, 0.0f)) } }));
        Zones.Import(kHall, ZoneWith({ { kHallAperture, At(Vec3d(40.0f, 1.0f, 0.0f), 90.0f) } }));
        Zones.Author({ Link(kDoor, kRoom, kRoomAperture, kHall, kHallAperture) });
        Zones.Resolve();
        ASSERT_EQ(Zones.Links().Active().size(), 1u);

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
                                                                       .Prefabs = &Prefabs,
                                                                       .Console = &Console,
                                                                       .Logging = &Logging });
        Schedule.Init();

        Wall = Box(Vec3d(0.0f, 1.0f, 3.0f), Vec3d(10.0f, 3.0f, 0.5f));
        Target = Box(Vec3d(35.0f, 1.0f, 0.0f), Vec3d(0.5f, 3.0f, 3.0f));
        Shooter = world.CreateEntity(PersistentStoragePartition);
        world.AddComponent<LocalTransform>(Shooter, LocalTransform{});
        world.AddComponent<WorldTransform>(Shooter, WorldTransform{});
        Bolt();
    }

    void TearDown() override { Schedule.Shutdown(); }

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

    EntityId Box(const Vec3d& centre, const Vec3d& half)
    {
        World& world = Zones.Entities();
        const EntityId entity = world.CreateEntity(PersistentStoragePartition);
        const Transform3f pose{ centre, Quatf::Identity(), Vec3d::One() };
        world.AddComponent<LocalTransform>(entity, LocalTransform{ pose });
        world.AddComponent<WorldTransform>(entity, WorldTransform{ pose });
        world.AddComponent<AttributeSet>(entity, AttributeSet{});
        (void)world.TryGet<AttributeSet>(entity)->Add(Health, 100.0f);
        BodyDesc body;
        body.Shape = CollisionShape::MakeBox(half);
        body.Position = centre;
        body.Motion = BodyMotion::Static;
        body.Layer = CollisionLayer::Static;
        body.UserData = PackEntity(entity);
        (void)Physics.AddBody(body);
        return entity;
    }

    EntityId Launch(const Vec3d& origin, EntityId instigator = {})
    {
        return System->Launch(ProjectileLaunch{ .Prefab = Prefab,
                                                .Instigator = instigator.IsValid() ? instigator : Shooter,
                                                .Origin = origin,
                                                .Direction = Vec3d(0.0f, 0.0f, 1.0f),
                                                .Tick = TickIndex + 1 });
    }

    void Tick()
    {
        ++TickIndex;
        ClearFrameRelocations(Zones.Entities());
        FixedLogicContext fixed{
            .Config = Config,
            .Runtime = Runtime,
            .Time = FixedSimTime{ .DeltaSeconds = kDt, .TickIndex = TickIndex },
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
    Vec3d Position(EntityId entity) { return Entities().TryGet<LocalTransform>(entity)->Value.Position; }
    float HealthOf(EntityId entity) { return Entities().TryGet<AttributeSet>(entity)->GetBase(Health); }
    bool Flying(EntityId entity) { return Entities().HasComponent<ProjectileMotion>(entity); }

    LinkedZones Zones;
    EngineConfig Config;
    RuntimeFrameLoop Runtime;
    ConsoleRegistry Console;
    LoggingProvider Logging;
    StoragePartitionSet Logic;
    EngineSchedule Schedule;
    PhysicsWorld Physics;
    StubPrefabSpawner Prefabs;
    AttributeRegistry* Attributes = nullptr;
    AttributeId Health;
    ProjectileSystem* System = nullptr;
    EntityId Shooter;
    EntityId Wall;
    EntityId Target;
    AssetId Prefab;
    std::uint64_t Shapes = 0;
    std::uint64_t TickIndex = 0;
};
} // namespace

TEST_F(ProjectileThroughLinkTest, ItCrossesOnTheTickItReachesTheApertureWithItsVelocityTurned)
{
    const EntityId bolt = Launch(Vec3d(0.0f, 1.0f, -4.5f));
    ASSERT_TRUE(bolt.IsValid());
    Ticks(4);
    EXPECT_NEAR(Position(bolt).Z, -0.5f, 1e-4f);
    const std::uint32_t before = RelocationSerialOf(Entities(), bolt);

    Tick();
    ASSERT_TRUE(Flying(bolt));
    EXPECT_NEAR((Position(bolt) - Vec3d(39.5f, 1.0f, 0.0f)).Magnitude(), 0.0f, 1e-3f)
        << "half the tick's flight on each side";
    const Vec3d velocity = Entities().TryGet<ProjectileMotion>(bolt)->Velocity;
    EXPECT_NEAR((velocity - Vec3d(-10.0f, 0.0f, 0.0f)).Magnitude(), 0.0f, 1e-3f);
    EXPECT_NEAR(Entities().TryGet<LocalTransform>(bolt)->Value.Rotation.RotateVector(Vec3d::Forward()).X, -1.0f, 1e-3f)
        << "it faces the way it now flies";
    EXPECT_EQ(RelocationSerialOf(Entities(), bolt), before + 1) << "a mirror never draws it between the apertures";
    const std::span<const FrameRelocation> relocations = Entities().GetResource<FrameRelocations>().All();
    ASSERT_EQ(relocations.size(), 1u);
    EXPECT_EQ(relocations[0].Entity, bolt);
    EXPECT_NEAR(relocations[0].TickFraction, 0.5f, 1e-3f);
}

TEST_F(ProjectileThroughLinkTest, ItStrikesWhatIsInFrontOfTheOtherAperture)
{
    const EntityId bolt = Launch(Vec3d(0.0f, 1.0f, -4.5f));
    Ticks(12);
    EXPECT_FALSE(Flying(bolt));
    EXPECT_FLOAT_EQ(HealthOf(Target), 90.0f);
    EXPECT_FLOAT_EQ(HealthOf(Wall), 100.0f) << "the wall behind the aperture it entered is never reached";
    EXPECT_NEAR(Position(bolt).X, 35.6f, 0.02f) << "it stopped where its sphere met the target";
}

TEST_F(ProjectileThroughLinkTest, ItsSplashIsCentredWhereItStoppedOnTheFarSide)
{
    Bolt([](Projectile& p) {
        p.SplashRadius = 2.0f;
        p.SplashEffect = "asset://effects/burn.sdata";
    });
    const EntityId beside = Box(Vec3d(36.5f, 1.0f, 1.2f), Vec3d(0.3f, 0.3f, 0.3f));
    const EntityId behindTheRoom = Box(Vec3d(1.5f, 1.0f, 1.5f), Vec3d(0.3f, 0.3f, 0.3f));
    const EntityId bolt = Launch(Vec3d(0.0f, 1.0f, -4.5f));
    Ticks(12);
    EXPECT_FALSE(Flying(bolt));
    EXPECT_FLOAT_EQ(HealthOf(Target), 90.0f);
    EXPECT_FLOAT_EQ(HealthOf(beside), 97.0f);
    EXPECT_FLOAT_EQ(HealthOf(behindTheRoom), 100.0f);
}

TEST_F(ProjectileThroughLinkTest, BesideTheApertureItStrikesTheWall)
{
    const EntityId bolt = Launch(Vec3d(3.0f, 1.0f, -4.5f));
    Ticks(12);
    EXPECT_FALSE(Flying(bolt));
    EXPECT_FLOAT_EQ(HealthOf(Wall), 90.0f);
    EXPECT_FLOAT_EQ(HealthOf(Target), 100.0f);
}

TEST_F(ProjectileThroughLinkTest, AProjectileOfTheZoneItCrossesFromMovesToTheOther)
{
    const EntityId guard = Entities().CreateEntity(Zones.PartitionOf(kRoom));
    Entities().AddComponent<LocalTransform>(guard, LocalTransform{});
    Entities().AddComponent<WorldTransform>(guard, WorldTransform{});
    const EntityId bolt = Launch(Vec3d(0.0f, 1.0f, -4.5f), guard);
    ASSERT_EQ(Entities().GetEntityPartition(bolt), Zones.PartitionOf(kRoom));
    Ticks(5);
    EXPECT_EQ(Entities().GetEntityPartition(bolt), Zones.PartitionOf(kHall));
    EXPECT_NEAR(Position(bolt).X, 39.5f, 1e-3f);
}
