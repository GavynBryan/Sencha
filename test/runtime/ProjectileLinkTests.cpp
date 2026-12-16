// A projectile flying into the front of a linked aperture: it is relocated through
// the link on the tick it crosses, its velocity turned with it, and it strikes and
// splashes what is in front of the other aperture.

#include <gtest/gtest.h>

#include "../net/StubPrefabSpawner.h"
#include "LinkedViewTestScene.h"
#include "LinkedZonesFixture.h"

#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <attributes/AttributeRegistry.h>
#include <attributes/AttributeSet.h>
#include <core/config/EngineConfig.h>
#include <core/console/ConsoleRegistry.h>
#include <core/logging/ILogSink.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/StoragePartitionSet.h>
#include <effects/EffectRegistry.h>
#include <gameplay_tags/GameplayTagContainer.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <math/Angle.h>
#include <physics/CollisionShapeCache.h>
#include <physics/LocalCollisionSets.h>
#include <physics/PhysicsWorld.h>
#include <physics/RigidBodyBinding.h>
#include <projectile/Projectile.h>
#include <projectile/ProjectileState.h>
#include <projectile/ProjectileSystem.h>
#include <render/MaterialCache.h>
#include <render/MaterialSetCache.h>
#include <render/PointLightComponent.h>
#include <render/extract/RenderViewExtraction.h>
#include <render/static_mesh/StaticMeshCache.h>
#include <runtime/RuntimeFrameLoop.h>
#include <time/SimClock.h>
#include <world/relocation/Relocation.h>
#include <world/relocation/RelocationSerial.h>
#include <world/transform/TransformPropagation.h>
#include <zone/DisplacedEntities.h>
#include <zone/ZonePackageImporter.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <span>
#include <string>
#include <utility>
#include <vector>

using namespace linked_zones;

namespace
{
constexpr double kDt = 0.1;

struct WarningLines final : ILogSink
{
    void Write(LogLevel level, std::string_view, std::string_view message) override
    {
        if (level == LogLevel::Warning)
            Lines.emplace_back(message);
    }

    std::size_t Containing(std::string_view text) const
    {
        return static_cast<std::size_t>(std::ranges::count_if(Lines, [&](const std::string& line) {
            return line.find(text) != std::string::npos;
        }));
    }

    std::vector<std::string> Lines;
};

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
                                                                       .LocalCollision = MeetsLocalCollision ? &Sets
                                                                                                             : nullptr,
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
    CollisionShapeCache CollisionShapes;
    LocalCollisionSets Sets{ Physics, CollisionShapes };
    bool MeetsLocalCollision = false;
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

// Each door set flat on a wall of its own, the flight meeting each door's local
// collision set as the engine's does.
class ProjectileThroughFlushWallTest : public ProjectileThroughLinkTest
{
protected:
    ProjectileThroughFlushWallTest() { MeetsLocalCollision = true; }

    void SetUp() override
    {
        Physics.SetShapeCache(&CollisionShapes);
        ProjectileThroughLinkTest::SetUp();
        RoomWall = Box(Vec3d(0.0f, 1.0f, 0.25f), Vec3d(6.0f, 4.0f, 0.25f));
        HallWall = Box(Vec3d(40.25f, 1.0f, 0.0f), Vec3d(0.25f, 4.0f, 6.0f));
        Sets.Reconcile(Zones.Links().Active());
        (void)Sets.BuildPending();
        ASSERT_TRUE(Sets.Find({ kDoor, DockSide::A }));
    }

    // A thin screen 2 cm in front of the hall's door, which the room's set holds 2 cm behind its own.
    EntityId ScreenInFrontOfTheHallDoor(GameplayTagId tag)
    {
        const EntityId screen = Box(Vec3d(39.9f, 1.0f, 0.0f), Vec3d(0.08f, 1.0f, 1.0f));
        Entities().AddComponent<GameplayTagContainer>(screen, GameplayTagContainer{});
        (void)Entities().TryGet<GameplayTagContainer>(screen)->Grant(tag);
        (void)Sets.BuildPending();
        return screen;
    }

    EntityId RoomWall;
    EntityId HallWall;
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

TEST_F(ProjectileThroughLinkTest, AProjectileStaysStoredWhereItWasLaunchedAndFliesOnIntoAZoneWithNoLogic)
{
    Zones.Participate(kHall, ZoneParticipation{ .Visible = true, .Physics = true });
    Zones.Resolve();
    Logic = StoragePartitionSet{};
    Logic.Add(PersistentStoragePartition);
    Logic.Add(Zones.PartitionOf(kRoom));
    const EntityId guard = Entities().CreateEntity(Zones.PartitionOf(kRoom));
    Entities().AddComponent<LocalTransform>(guard, LocalTransform{});
    Entities().AddComponent<WorldTransform>(guard, WorldTransform{});
    const EntityId bolt = Launch(Vec3d(0.0f, 1.0f, -4.5f), guard);
    ASSERT_EQ(Entities().GetEntityPartition(bolt), Zones.PartitionOf(kRoom));
    Ticks(5);
    EXPECT_EQ(Entities().GetEntityPartition(bolt), Zones.PartitionOf(kRoom))
        << "stored in the zone it was launched in, as across a dock";
    EXPECT_NEAR(Position(bolt).X, 39.5f, 1e-3f);
    Tick();
    EXPECT_NEAR(Position(bolt).X, 38.5f, 1e-3f) << "its logic runs where it is stored, so it flies on";
}

TEST_F(ProjectileThroughLinkTest, AZoneOutsideThePhysicsSetIsNotEnteredAndTheWallBehindIsStruck)
{
    Zones.Participate(kHall, ZoneParticipation{ .Visible = true, .Logic = true });
    Zones.Resolve();
    const EntityId bolt = Launch(Vec3d(0.0f, 1.0f, -4.5f));
    Ticks(12);
    EXPECT_FALSE(Flying(bolt));
    EXPECT_FLOAT_EQ(HealthOf(Wall), 90.0f) << "nothing over there would meet it";
    EXPECT_FLOAT_EQ(HealthOf(Target), 100.0f);
    EXPECT_EQ(RelocationSerialOf(Entities(), bolt), 0u);
}

TEST_F(ProjectileThroughLinkTest, ARemainderReachingASecondApertureStopsInFrontOfItAndCrossesNextTick)
{
    constexpr ZoneId kAnnex{ 0x83 };
    constexpr LinkId kWindow{ 0xe2 };
    constexpr PersistentEntityId kHallWindow{ 0x21 };
    constexpr PersistentEntityId kAnnexWindow{ 0x30 };
    Zones.Import(kAnnex, ZoneWith({ { kAnnexWindow, At(Vec3d(80.0f, 1.0f, 0.0f)) } }));
    EntityBuildPackage window = ZoneWith({ { kHallWindow, At(Vec3d(39.7f, 1.0f, 0.0f), -90.0f) } });
    ZoneImportError error;
    ASSERT_TRUE(ImportPackageIntoPartition(Entities(), Zones.Schema, window, Zones.PartitionOf(kHall),
                                           ZoneStateScope{}, &error))
        << error.Message;
    Zones.Author({ Link(kWindow, kHall, kHallWindow, kAnnex, kAnnexWindow) });
    Zones.Resolve();
    ASSERT_EQ(Zones.Links().Active().size(), 2u);
    Logic.Add(Zones.PartitionOf(kAnnex));

    const EntityId bolt = Launch(Vec3d(0.0f, 1.0f, -4.5f));
    Ticks(5);
    EXPECT_EQ(RelocationSerialOf(Entities(), bolt), 1u);
    EXPECT_NEAR(Position(bolt).X, 39.7f, 1e-3f) << "it stopped in front of the window, not behind it";
    Tick();
    EXPECT_EQ(RelocationSerialOf(Entities(), bolt), 2u) << "and crossed it on the next tick";
    EXPECT_NEAR(Position(bolt).Z, -1.0f + 1e-4f, 1e-2f) << "a tick's flight out of the annex's window";
}

TEST_F(ProjectileThroughFlushWallTest, ItPassesADoorSetFlatOnItsWallAndStrikesWhatIsInFrontOfTheOther)
{
    const EntityId bolt = Launch(Vec3d(0.0f, 1.0f, -4.5f));
    Ticks(12);
    EXPECT_FALSE(Flying(bolt));
    EXPECT_EQ(RelocationSerialOf(Entities(), bolt), 1u);
    EXPECT_FLOAT_EQ(HealthOf(Target), 90.0f);
    EXPECT_FLOAT_EQ(HealthOf(RoomWall), 100.0f) << "the wall the door is set on is open in the door";
    EXPECT_FLOAT_EQ(HealthOf(HallWall), 100.0f);
    EXPECT_NEAR(Position(bolt).X, 35.6f, 0.02f);
}

// The distance it starts from sets where its ticks end: some end with its sphere on the
// door's plane and its centre still in front of it.
TEST_F(ProjectileThroughFlushWallTest, ItPassesTheDoorWhereverItsTicksEnd)
{
    Bolt([](Projectile& p) { p.Speed = 4.0f; });
    const auto passes = [&](float degrees, float distance) {
        const Vec3d direction(std::sin(ToRadians(degrees)), 0.0f, std::cos(ToRadians(degrees)));
        const EntityId bolt = Launch(Vec3d(0.0f, 1.0f, 0.0f) - direction * distance, {}, direction);
        Ticks(5);
        EXPECT_TRUE(Flying(bolt)) << degrees << " degrees, from " << distance << " m";
        EXPECT_EQ(RelocationSerialOf(Entities(), bolt), 1u) << degrees << " degrees, from " << distance << " m";
        Entities().DestroyEntity(bolt);
    };
    for (const float degrees : { 0.0f, 30.0f, 60.0f })
        for (int start = 0; start < 40; ++start)
            passes(degrees, 1.0f + 0.01f * static_cast<float>(start));
    EXPECT_FLOAT_EQ(HealthOf(RoomWall), 100.0f);
    EXPECT_FLOAT_EQ(HealthOf(HallWall), 100.0f);
}

// Both doors of one link on the two walls of a corner, so a bolt leaving one may reach the
// other within a tick. Whatever it strikes, it is never a wall across an opening.
TEST_F(ProjectileThroughFlushWallTest, InACornerOfTwoDoorsItNeverStrikesAWallAcrossAnOpening)
{
    constexpr LinkId kCorner{ 0xe5 };
    constexpr PersistentEntityId kBack{ 0x60 };
    constexpr PersistentEntityId kSide{ 0x61 };
    ZoneImportError error;
    ASSERT_TRUE(ImportPackageIntoPartition(Entities(), Zones.Schema,
                                           ZoneWith({ { kBack, At(Vec3d(100.0f, 1.0f, 0.0f)) },
                                                      { kSide, At(Vec3d(101.5f, 1.0f, -1.5f), 90.0f) } }),
                                           Zones.PartitionOf(kRoom), ZoneStateScope{}, &error))
        << error.Message;
    Zones.Author({ Link(kCorner, kRoom, kBack, kRoom, kSide) });
    Zones.Resolve();
    const EntityId back = Box(Vec3d(99.0f, 1.0f, 0.25f), Vec3d(3.0f, 4.0f, 0.25f));
    const EntityId side = Box(Vec3d(101.75f, 1.0f, -3.0f), Vec3d(0.25f, 4.0f, 3.0f));
    Sets.Reconcile(Zones.Links().Active());
    (void)Sets.BuildPending();
    ASSERT_TRUE(Sets.Find({ kCorner, DockSide::A }));

    constexpr float radius = 0.05f;
    std::uint32_t crossings = 0;
    for (const float speed : { 1.333f, 4.0f, 12.0f })
    {
        Bolt([speed](Projectile& p) {
            p.Speed = speed;
            p.Radius = radius;
        });
        for (int angle = -70; angle <= 70; angle += 10)
            for (int start = 0; start < 12; ++start)
            {
                const float yaw = ToRadians(static_cast<float>(angle));
                const Vec3d direction(std::sin(yaw), 0.0f, std::cos(yaw));
                const EntityId bolt = Launch(Vec3d(100.0f, 1.0f, 0.0f) - direction * (0.5f + 0.013f * static_cast<float>(start)),
                                             {}, direction);
                const float backBefore = HealthOf(back);
                const float sideBefore = HealthOf(side);
                for (int tick = 0; tick < 20 && Entities().IsAlive(bolt) && Flying(bolt); ++tick)
                    Tick();
                const Vec3d at = Position(bolt);
                const float inside = 1.0f - 2.0f * radius;
                if (HealthOf(back) < backBefore)
                {
                    EXPECT_GT(std::abs(at.X - 100.0f), inside) << speed << " m/s, " << angle << " degrees, start " << start;
                }
                if (HealthOf(side) < sideBefore)
                {
                    EXPECT_GT(std::abs(at.Z + 1.5f), inside) << speed << " m/s, " << angle << " degrees, start " << start;
                }
                crossings += RelocationSerialOf(Entities(), bolt);
                (void)Entities().TryGet<AttributeSet>(back)->SetBase(Health, 100.0f);
                (void)Entities().TryGet<AttributeSet>(side)->SetBase(Health, 100.0f);
                Entities().DestroyEntity(bolt);
            }
    }
    EXPECT_GT(crossings, 3u * 15u * 12u) << "more than one crossing a bolt: some pass both doors";
}

TEST_F(ProjectileThroughFlushWallTest, OnTheRimItStrikesTheWallTheDoorIsSetOn)
{
    const EntityId bolt = Launch(Vec3d(0.95f, 1.0f, -4.5f));
    Ticks(12);
    EXPECT_FALSE(Flying(bolt));
    EXPECT_EQ(RelocationSerialOf(Entities(), bolt), 0u);
    EXPECT_FLOAT_EQ(HealthOf(RoomWall), 90.0f) << "struck as itself, through the door's set";
    EXPECT_FLOAT_EQ(HealthOf(Target), 100.0f);
}

// A sphere meets geometry the exit's set carried before its centre reaches the entry's plane,
// so the contact is behind the exit's plane, inside the wall the exit is set on. What it
// passes, it flies on past from the exit.
TEST_F(ProjectileThroughFlushWallTest, APassThroughShotMeetingCarriedGeometryBeforeTheApertureFliesOnFromTheExit)
{
    GameplayTagRegistry& tags = Entities().AddResource<GameplayTagRegistry>();
    const GameplayTagId penetrable = *tags.RegisterTag("Test.Penetrable");
    Bolt([&](Projectile& p) {
        p.PassesThrough = penetrable;
        p.MaxHits = 2;
    });
    const EntityId screen = ScreenInFrontOfTheHallDoor(penetrable);

    const EntityId bolt = Launch(Vec3d(0.0f, 1.0f, -4.5f));
    Ticks(12);
    EXPECT_FALSE(Flying(bolt));
    EXPECT_EQ(RelocationSerialOf(Entities(), bolt), 1u);
    EXPECT_FLOAT_EQ(HealthOf(screen), 90.0f) << "struck as itself, on the far side of the door";
    EXPECT_FLOAT_EQ(HealthOf(HallWall), 100.0f) << "the wall the exit is set on is not entered from inside";
    EXPECT_FLOAT_EQ(HealthOf(Target), 90.0f) << "it flew on through the hall";
    EXPECT_NEAR(Position(bolt).X, 35.6f, 0.02f);
}

TEST_F(ProjectileThroughFlushWallTest, AShotThatIgnoresCarriedGeometryItMeetsBeforeTheApertureFliesOnFromTheExit)
{
    GameplayTagRegistry& tags = Entities().AddResource<GameplayTagRegistry>();
    const GameplayTagId ghost = *tags.RegisterTag("Test.Ghost");
    Bolt([&](Projectile& p) { p.Ignores = ghost; });
    const EntityId screen = ScreenInFrontOfTheHallDoor(ghost);

    const EntityId bolt = Launch(Vec3d(0.0f, 1.0f, -4.5f));
    Ticks(12);
    EXPECT_FALSE(Flying(bolt));
    EXPECT_EQ(RelocationSerialOf(Entities(), bolt), 1u);
    EXPECT_FLOAT_EQ(HealthOf(screen), 100.0f) << "neither struck nor in the way";
    EXPECT_FLOAT_EQ(HealthOf(HallWall), 100.0f);
    EXPECT_FLOAT_EQ(HealthOf(Target), 90.0f);
    EXPECT_NEAR(Position(bolt).X, 35.6f, 0.02f);
}

// A sphere past LocalCollisionSets::QueryShapeReach meets the level's wall where the door is set,
// so the door is solid to it: each such sweep is counted, and a run of ticks that has any is logged
// when it starts and when it ends.
TEST_F(ProjectileThroughFlushWallTest, ASphereBeyondTheQueryReachIsCountedAndLoggedOncePerRun)
{
    WarningLines& warnings = Logging.AddSink<WarningLines>();
    Bolt([](Projectile& p) { p.Radius = LocalCollisionSets::QueryShapeReach + 0.25f; });
    for (int launched = 0; launched < 3; ++launched)
    {
        ASSERT_TRUE(Launch(Vec3d(0.0f, 1.0f, -4.7f)).IsValid());
        Tick();
    }
    Ticks(8);
    EXPECT_EQ(System->BeyondReach(), 3u) << "one sweep each, the tick its sphere reached the plane";
    EXPECT_FLOAT_EQ(HealthOf(RoomWall), 70.0f) << "struck at the wall across the door, not passed through it";
    EXPECT_EQ(warnings.Containing("larger than a local collision set"), 1u) << "when the run of ticks started";
    EXPECT_EQ(warnings.Containing("is beyond a local collision set"), 1u) << "and when it ended";
}

TEST_F(ProjectileThroughFlushWallTest, ASphereTheSetsServeIsNotCounted)
{
    WarningLines& warnings = Logging.AddSink<WarningLines>();
    const EntityId bolt = Launch(Vec3d(0.0f, 1.0f, -4.5f));
    Ticks(12);
    EXPECT_EQ(RelocationSerialOf(Entities(), bolt), 1u);
    EXPECT_EQ(System->BeyondReach(), 0u);
    EXPECT_TRUE(warnings.Lines.empty());
}

namespace
{
// An eye in the room 6 m in front of its door, looking through it into the hall.
class ProjectileSeenThroughLinkTest : public ProjectileThroughLinkTest
{
protected:
    EntityId Guard()
    {
        const EntityId guard = Entities().CreateEntity(Zones.PartitionOf(kRoom));
        Entities().AddComponent<LocalTransform>(guard, LocalTransform{});
        Entities().AddComponent<WorldTransform>(guard, WorldTransform{});
        return guard;
    }

    EntityId LitBolt()
    {
        const EntityId bolt = Launch(Vec3d(0.0f, 1.0f, -4.5f), Guard());
        Entities().AddComponent<PointLightComponent>(bolt, PointLightComponent{ .Intensity = 1.0f, .Range = 2.0f });
        return bolt;
    }

    // A second link from a window in the hall, 3 m in front of the hall's door
    // and facing it, to an end in `exit` at `at` facing -Z.
    void HallWindowTo(ZoneId exit, const Vec3d& at)
    {
        constexpr LinkId kWindow{ 0xe3 };
        constexpr PersistentEntityId kHallWindow{ 0x22 };
        constexpr PersistentEntityId kExitWindow{ 0x40 };
        Place(kHall, kHallWindow, At(Vec3d(37.0f, 1.0f, 0.0f), -90.0f));
        Place(exit, kExitWindow, At(at));
        Zones.Author({ Link(kWindow, kHall, kHallWindow, exit, kExitWindow) });
        Zones.Resolve();
        ASSERT_EQ(Zones.Links().Active().size(), 2u);
    }

    void Place(ZoneId zone, PersistentEntityId id, const Transform3f& pose)
    {
        ZoneImportError error;
        ASSERT_TRUE(ImportPackageIntoPartition(Entities(), Zones.Schema, ZoneWith({ { id, pose } }),
                                               Zones.PartitionOf(zone), ZoneStateScope{}, &error))
            << error.Message;
    }

    std::span<const DisplacedEntity> Displaced()
    {
        const DisplacedEntities* displaced = std::as_const(Entities()).TryGetResource<DisplacedEntities>();
        return displaced != nullptr ? displaced->Entries() : std::span<const DisplacedEntity>{};
    }

    // The lights the view through the room's door extracts, by their x.
    std::vector<float> LightsSeenInTheHall()
    {
        PropagateTransforms(Entities());
        std::array<RenderViewFrame, kMaxRenderViews> views;
        views[kMainRenderView].Camera = LinkedViewTestScene::Eye(Vec3d(0.0f, 1.0f, -6.0f), 180.0f);
        views[kMainRenderView].DirectionProjection = views[kMainRenderView].Camera.Projection;
        LinkedViewFrame state;
        RenderViewExtraction extraction;
        StaticMeshCache meshes{ Logging, GpuBuffers{} };
        MaterialCache materials;
        MaterialSetCache materialSets;
        const std::size_t records = extraction.ExtractLinkedViews(
            LinkedViewExtractInputs{ .Entities = Entities(),
                                     .Active = Zones.Links().Active(),
                                     .Caches = RenderExtractCaches{ meshes, materials, materialSets },
                                     .Extent = RenderExtent{ 1280, 720 },
                                     .Settings = LinkedViewSettings{ .MaxViews = 1 } },
            views, state, nullptr);
        EXPECT_EQ(records, 2u) << "one view, through the room's door";
        std::vector<float> lights;
        for (std::uint32_t light = 0; records == 2u && light < views[1].Lights.Count; ++light)
            lights.push_back(views[1].Lights.Lights[light].PositionRange.X);
        return lights;
    }
};
} // namespace

TEST_F(ProjectileSeenThroughLinkTest, CrossingALinkCarriesTheBoltsRollThroughTheMapping)
{
    const Vec3d climbing = Vec3d(0.0f, 0.2f, 1.0f).Normalized();
    const EntityId bolt = Launch(Vec3d(0.0f, 1.0f, -4.5f), {}, climbing);
    Tick();
    const auto rotationOf = [&] { return Entities().TryGet<LocalTransform>(bolt)->Value.Rotation; };
    const Quatf before = rotationOf();
    Ticks(4);
    ASSERT_EQ(RelocationSerialOf(Entities(), bolt), 1u) << "through the door";
    const Quatf expected = Zones.Links().Active()[0].AToB.Rotation * before;
    const Quatf after = rotationOf();
    EXPECT_NEAR(std::abs(expected.Dot(after)), 1.0f, 1e-4f) << "straight flight through a link turns the bolt as the link turns it";
}

TEST_F(ProjectileSeenThroughLinkTest, AViewOfTheZoneItCrossedIntoDrawsItThoughItIsStoredWhereItWasLaunched)
{
    const EntityId bolt = LitBolt();
    Ticks(5);
    ASSERT_EQ(Entities().GetEntityPartition(bolt), Zones.PartitionOf(kRoom));
    ASSERT_NEAR(Position(bolt).X, 39.5f, 1e-3f);
    const std::vector<float> seen = LightsSeenInTheHall();
    ASSERT_EQ(seen.size(), 1u) << "the bolt stands in the hall";
    EXPECT_NEAR(seen[0], 39.5f, 1e-3f);
}

TEST_F(ProjectileSeenThroughLinkTest, CrossingBackIntoTheZoneStoringItForgetsWhereItStood)
{
    HallWindowTo(kRoom, Vec3d(0.0f, 1.0f, -10.0f));
    const EntityId bolt = LitBolt();
    Ticks(5);
    ASSERT_EQ(Displaced().size(), 1u);
    EXPECT_EQ(Displaced()[0].Entity, bolt);
    EXPECT_EQ(Displaced()[0].Zone, kHall);
    Ticks(3);
    ASSERT_EQ(RelocationSerialOf(Entities(), bolt), 2u) << "back through the window into the room";
    EXPECT_TRUE(Displaced().empty());
    EXPECT_TRUE(LightsSeenInTheHall().empty());
}

TEST_F(ProjectileSeenThroughLinkTest, CrossingOnIntoAThirdZoneRecordsThatZone)
{
    constexpr ZoneId kAnnex{ 0x83 };
    Zones.Import(kAnnex, ZoneWith({}));
    Logic.Add(Zones.PartitionOf(kAnnex));
    HallWindowTo(kAnnex, Vec3d(80.0f, 1.0f, 0.0f));
    const EntityId bolt = LitBolt();
    Ticks(8);
    ASSERT_EQ(RelocationSerialOf(Entities(), bolt), 2u);
    EXPECT_EQ(Entities().GetEntityPartition(bolt), Zones.PartitionOf(kRoom));
    ASSERT_EQ(Displaced().size(), 1u);
    EXPECT_EQ(Displaced()[0].Zone, kAnnex);
    EXPECT_EQ(Displaced()[0].StandsIn, Zones.PartitionOf(kAnnex));
    EXPECT_TRUE(LightsSeenInTheHall().empty());
}

TEST_F(ProjectileSeenThroughLinkTest, OnceItEndsAndGoesNoViewFindsItAndThePruneDropsIt)
{
    const EntityId bolt = LitBolt();
    Ticks(5);
    ASSERT_EQ(Displaced().size(), 1u);
    Ticks(7 + 8);
    ASSERT_FALSE(Entities().IsAlive(bolt)) << "it struck the target and lingered";
    EXPECT_TRUE(LightsSeenInTheHall().empty());
    Entities().GetResource<DisplacedEntities>().Prune(Zones.Runtime);
    EXPECT_TRUE(Displaced().empty());
}

TEST_F(ProjectileSeenThroughLinkTest, ALinkWithinTheZoneStoringItRecordsNothing)
{
    constexpr LinkId kLoop{ 0xe4 };
    constexpr PersistentEntityId kNear{ 0x50 };
    constexpr PersistentEntityId kFar{ 0x51 };
    Place(kRoom, kNear, At(Vec3d(5.0f, 1.0f, 0.0f)));
    Place(kRoom, kFar, At(Vec3d(5.0f, 1.0f, -30.0f)));
    Zones.Author({ Link(kLoop, kRoom, kNear, kRoom, kFar) });
    Zones.Resolve();
    const EntityId bolt = System->Launch(ProjectileLaunch{ .Prefab = Prefab,
                                                           .Instigator = Guard(),
                                                           .Origin = Vec3d(5.0f, 1.0f, -4.5f),
                                                           .Direction = Vec3d(0.0f, 0.0f, 1.0f),
                                                           .Tick = TickIndex + 1 });
    Ticks(5);
    ASSERT_EQ(RelocationSerialOf(Entities(), bolt), 1u);
    EXPECT_NEAR(Position(bolt).Z, -30.5f, 1e-3f);
    EXPECT_EQ(Entities().GetEntityPartition(bolt), Zones.PartitionOf(kRoom));
    EXPECT_TRUE(Displaced().empty());
}

TEST_F(ProjectileSeenThroughLinkTest, TheMainViewDrawsItWhenOnlyTheZoneItStandsInIsVisible)
{
    const EntityId bolt = LitBolt();
    Ticks(5);
    ASSERT_EQ(Entities().GetEntityPartition(bolt), Zones.PartitionOf(kRoom));
    PropagateTransforms(Entities());
    StoragePartitionSet visible;
    visible.Add(PersistentStoragePartition);
    visible.Add(Zones.PartitionOf(kHall));
    RenderViewFrame main;
    main.Camera = LinkedViewTestScene::Eye(Vec3d(30.0f, 1.0f, 0.0f), -90.0f);
    RenderViewExtraction extraction;
    extraction.ExtractLights(Entities(), visible, main, nullptr);
    ASSERT_EQ(main.Lights.Count, 1u) << "the room is not visible, the hall is";
    EXPECT_NEAR(main.Lights.Lights[0].PositionRange.X, 39.5f, 1e-3f);
}
