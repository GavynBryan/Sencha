// The local collision sets as the physics step wires them: residency changes
// reach them, they are built before anything sweeps, a rebuild never leaves a
// sweep without one, and teardown frees them (docs/physics/local-collision.md).

#include "LinkCrossingHost.h"

#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <core/logging/LoggingProvider.h>
#include <physics/PhysicsQueries.h>
#include <physics/PhysicsRegistration.h>
#include <physics/PhysicsStepSystem.h>
#include <physics/components/Collider.h>
#include <time/ActorTime.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <span>
#include <string>
#include <string_view>
#include <vector>

using namespace LinkCrossingTest;

namespace
{
    constexpr StoragePartitionId kNearZone{ 1 };
    constexpr StoragePartitionId kFarZone{ 2 };
    constexpr float kEveryTick = 1.0f / 60.0f;

    // The room's door faces -Z at the origin, spanning x -1..1 and y -1..3; the
    // hall's faces -X at x = 40, spanning z -1..1: the layout LinkCrossingTest::DoorWorld uses.
    ResolvedLink DoorLink()
    {
        const Transform3f room{ Vec3d(0.0f, 1.0f, 0.0f), Quatf::Identity(), Vec3d::One() };
        const Transform3f hall{ Vec3d(40.0f, 1.0f, 0.0f), Quatf::FromAxisAngle(Vec3d::Up(), ToRadians(90.0f)),
                                Vec3d::One() };
        ResolvedLink link;
        link.Id = kDoor;
        link.FrameA = MakeApertureFrame(room, Vec2d{ 1.0f, 2.0f });
        link.FrameB = MakeApertureFrame(hall, Vec2d{ 1.0f, 2.0f });
        link.AToB = ApertureMapping(link.FrameA, link.FrameB);
        link.BToA = InverseRigidMapping(link.AToB);
        link.ParticipationA = kPlayed;
        link.ParticipationB = kPlayed;
        return link;
    }

    struct StepSetsTest : ::testing::Test
    {
        StepSetsTest()
            : Lines(Logging.AddSink<LogLines>())
        {
            Entities.RegisterComponent<LocalTransform>();
            RegisterPhysicsComponents(Entities);
            Entities.RegisterComponent<MotionRequest>();
            Entities.RegisterComponent<KinematicState>();
            Entities.RegisterComponent<SupportState>();
            Entities.RegisterComponent<ActorTimeDilated>();
            RegisterPhysics(Schedule);
            Schedule.Init();
            Step = Schedule.Get<PhysicsStepSystem>();
            Step->SetLog(&Logging.GetLogger<PhysicsStepSystem>());
            Partitions.Add(StoragePartitionId::Default());
            Partitions.Add(kNearZone);
            Partitions.Add(kFarZone);
        }

        LocalCollisionSets& Sets() { return *Step->GetCharacterMovers().LocalCollision(); }

        void HoldTheDoor(const ResolvedLink& link = DoorLink()) { Sets().Reconcile(std::span(&link, 1)); }

        EntityId Prop(StoragePartitionId partition, const Vec3d& halfExtents, const Vec3d& centre)
        {
            const EntityId entity = Entities.CreateEntity(partition);
            Entities.AddComponent<LocalTransform>(entity,
                                                  LocalTransform{ Transform3f{ centre, Quatf::Identity(), Vec3d::One() } });
            Entities.AddComponent<Collider>(entity, Collider{ CollisionShape::MakeBox(halfExtents) });
            return entity;
        }

        EntityId Character(const Vec3d& centre, const CharacterController& shape = {})
        {
            const EntityId entity = Entities.CreateEntity(StoragePartitionId::Default());
            Entities.AddComponent<LocalTransform>(entity,
                                                  LocalTransform{ Transform3f{ centre, Quatf::Identity(), Vec3d::One() } });
            Entities.AddComponent<CharacterController>(entity, shape);
            Entities.AddComponent<MotionRequest>(entity, MotionRequest{});
            Entities.AddComponent<KinematicState>(entity, KinematicState{});
            Entities.AddComponent<SupportState>(entity, SupportState{});
            return entity;
        }

        void Push(EntityId entity, const Vec3d& velocity)
        {
            MotionRequest* request = Entities.TryGet<MotionRequest>(entity);
            request->Velocity = velocity;
            request->UpAxis = Vec3d::Up();
        }

        void Tick()
        {
            PhysicsContext context{ Config, Runtime, { kEveryTick, ++TickIndex }, Entities, Partitions, nullptr };
            Schedule.RunPhysics(context);
        }

        void LeavePhysics(ZoneId zone, StoragePartitionId partition)
        {
            const ZoneResidencyChange change{ ZoneResidencyChangeKind::ParticipationChanged, zone, partition,
                                              kPlayed, ZoneParticipation{} };
            ZoneResidencyContext context{ Config, Entities, std::span(&change, 1) };
            Schedule.RunZoneResidency(context);
            Partitions.Remove(partition);
        }

        void ReturnToPhysics(StoragePartitionId partition) { Partitions.Add(partition); }

        // Metres down from above the point to the first static collision the set at A meets there.
        float DropOnto(const Vec3d& above)
        {
            const std::optional<StaticCollisionSource> set = Sets().Find({ kDoor, DockSide::A });
            EXPECT_TRUE(set.has_value());
            const RaycastHit hit = PhysicsQueries(Step->GetSimulation())
                                       .Raycast(above, Vec3d(0.0f, -1.0f, 0.0f), 20.0f,
                                                PhysicsQueryFilter{ .StaticCollision = set.value_or(
                                                                        StaticCollisionSource{}) });
            return hit.Hit ? hit.Distance : -1.0f;
        }

        EngineConfig Config;
        RuntimeFrameLoop Runtime;
        World Entities;
        EngineSchedule Schedule;
        StoragePartitionSet Partitions;
        LoggingProvider Logging;
        LogLines& Lines;
        PhysicsStepSystem* Step = nullptr;
        std::uint64_t TickIndex = 0;
    };
}

TEST_F(StepSetsTest, AResidencyChangeReachesTheSetsOfTheLinksItsGeometryIsNear)
{
    (void)Prop(StoragePartitionId::Default(), Vec3d(4.0f, 0.5f, 4.0f), Vec3d(0.0f, -0.5f, 0.0f));
    (void)Prop(kNearZone, Vec3d(0.5f, 0.5f, 0.5f), Vec3d(2.0f, 0.5f, -2.0f));
    (void)Prop(kFarZone, Vec3d(0.5f, 0.5f, 0.5f), Vec3d(500.0f, 0.5f, 500.0f));
    HoldTheDoor();
    Tick();
    ASSERT_EQ(Sets().Stats().Builds, 1u);
    EXPECT_NEAR(DropOnto(Vec3d(2.0f, 3.0f, -2.0f)), 2.0f, 1e-3f) << "the crate's top stands in the set";

    LeavePhysics(ZoneId{ 2 }, kFarZone);
    Tick();
    EXPECT_EQ(Sets().Stats().Builds, 1u) << "a zone nowhere near an aperture rebuilds nothing";

    const StaticCollisionSource before = *Sets().Find({ kDoor, DockSide::A });
    LeavePhysics(ZoneId{ 1 }, kNearZone);
    EXPECT_EQ(*Sets().Find({ kDoor, DockSide::A }), before) << "the old set serves until the build";
    Tick();
    EXPECT_EQ(Sets().Stats().Builds, 2u);
    EXPECT_NE(*Sets().Find({ kDoor, DockSide::A }), before);
    EXPECT_NEAR(DropOnto(Vec3d(2.0f, 3.0f, -2.0f)), 3.0f, 1e-3f) << "the zone left Physics, and its crate with it";

    ReturnToPhysics(kNearZone);
    Tick();
    EXPECT_EQ(Sets().Stats().Builds, 3u);
    EXPECT_NEAR(DropOnto(Vec3d(2.0f, 3.0f, -2.0f)), 2.0f, 1e-3f);
}

// A wall flush on the door, and a character half a tick from it moving fast
// enough to end the tick behind it: it gets there only if the set it moves
// against was built in the same physics phase, before it swept.
TEST_F(StepSetsTest, ACharacterMovesAgainstASetBuiltInTheSameTick)
{
    (void)Prop(StoragePartitionId::Default(), Vec3d(4.0f, 0.5f, 2.0f), Vec3d(0.0f, -0.5f, -2.0f));
    (void)Prop(StoragePartitionId::Default(), Vec3d(4.0f, 2.5f, 0.1f), Vec3d(0.0f, 1.5f, 0.1f));
    (void)Prop(StoragePartitionId::Default(), Vec3d(0.1f, 2.5f, 4.0f), Vec3d(40.1f, 1.5f, 0.0f));
    (void)Prop(StoragePartitionId::Default(), Vec3d(4.0f, 0.5f, 4.0f), Vec3d(36.0f, -0.5f, 0.0f));
    const EntityId walker = Character(Vec3d(0.0f, 0.95f, -0.32f));
    HoldTheDoor();
    ASSERT_EQ(Sets().Stats().Builds, 0u);
    ASSERT_FALSE(Sets().Find({ kDoor, DockSide::A }));

    Push(walker, Vec3d(0.0f, 0.0f, 30.0f));
    Tick();
    EXPECT_EQ(Sets().Stats().Builds, 1u);
    EXPECT_GT(Entities.TryGet<LocalTransform>(walker)->Value.Position.Z, 0.1f)
        << "through the opening the set cut in the wall";
}

// Rebuilding at a stale mark or after the aperture moved never leaves the
// sweep of that tick without a set: it moves against the new one, in the same tick.
TEST_F(StepSetsTest, ARebuiltSetServesTheSweepOfTheTickThatRebuiltIt)
{
    (void)Prop(StoragePartitionId::Default(), Vec3d(4.0f, 0.5f, 2.0f), Vec3d(0.0f, -0.5f, -2.0f));
    (void)Prop(StoragePartitionId::Default(), Vec3d(4.0f, 2.5f, 0.1f), Vec3d(0.0f, 1.5f, 0.1f));
    (void)Prop(StoragePartitionId::Default(), Vec3d(4.0f, 0.5f, 4.0f), Vec3d(36.0f, -0.5f, 0.0f));
    HoldTheDoor();
    Tick();
    const StaticCollisionSource first = *Sets().Find({ kDoor, DockSide::A });

    const EntityId walker = Character(Vec3d(0.0f, 0.95f, -0.32f));
    Tick();
    (void)Prop(kNearZone, Vec3d(0.5f, 0.5f, 0.5f), Vec3d(3.0f, 0.5f, -2.0f));
    EXPECT_EQ(*Sets().Find({ kDoor, DockSide::A }), first) << "marked stale by the new crate, not yet rebuilt";
    Push(walker, Vec3d(0.0f, 0.0f, 30.0f));
    Tick();
    const StaticCollisionSource second = *Sets().Find({ kDoor, DockSide::A });
    EXPECT_NE(second, first);
    EXPECT_EQ(Sets().Stats().Builds, 2u);
    EXPECT_GT(Entities.TryGet<LocalTransform>(walker)->Value.Position.Z, 0.1f)
        << "moved against the replacement in the tick it was made";

    ResolvedLink moved = DoorLink();
    moved.FrameA.Origin.X += 0.5f;
    HoldTheDoor(moved);
    EXPECT_EQ(*Sets().Find({ kDoor, DockSide::A }), second) << "a frame that moved is built again at the next build";
    Tick();
    EXPECT_EQ(Sets().Stats().Builds, 3u);
    EXPECT_NE(*Sets().Find({ kDoor, DockSide::A }), second);
}

TEST_F(StepSetsTest, TeardownWithSetsAliveFreesTheirBodiesAndShapes)
{
    (void)Prop(StoragePartitionId::Default(), Vec3d(4.0f, 0.5f, 4.0f), Vec3d(0.0f, -0.5f, 0.0f));
    HoldTheDoor();
    Tick();
    ASSERT_EQ(Sets().Stats().Alive, 2u);
    PhysicsWorld& physics = Step->GetSimulation();
    const std::uint32_t withSets = physics.BodyCount();
    const std::size_t shapes = Step->GetShapeCache().Count();

    Sets().Clear();
    EXPECT_EQ(physics.BodyCount(), withSets - 2u);
    EXPECT_LT(Step->GetShapeCache().Count(), shapes);
    EXPECT_EQ(Sets().Stats().Alive, 0u);

    HoldTheDoor();
    Tick();
    ASSERT_EQ(Sets().Stats().Alive, 2u);
    // The schedule, and with it the step system, is destroyed with the sets alive.
}

TEST(PhysicsStepSystemTeardown, DestroyingTheSystemWithSetsAliveIsClean)
{
    PhysicsStepSystem step;
    World entities;
    entities.RegisterComponent<LocalTransform>();
    RegisterPhysicsComponents(entities);
    EngineConfig config;
    RuntimeFrameLoop runtime;
    StoragePartitionSet partitions;
    partitions.Add(StoragePartitionId::Default());
    (void)AddStaticBox(step.GetSimulation(), Vec3d(4.0f, 0.5f, 4.0f), Vec3d(0.0f, -0.5f, 0.0f));
    const ResolvedLink link = DoorLink();
    step.GetCharacterMovers().LocalCollision()->Reconcile(std::span(&link, 1));
    PhysicsContext context{ config, runtime, { kEveryTick, 1 }, entities, partitions, nullptr };
    step.Physics(context);
    ASSERT_EQ(step.GetCharacterMovers().LocalCollision()->Stats().Alive, 2u);
}

// A capsule beyond the default reach with a speed limit that asks for far more than a set may reach.
TEST_F(StepSetsTest, AnAskPastTheMaximumReachIsRefusedOnceAndNeverGathered)
{
    (void)Prop(StoragePartitionId::Default(), Vec3d(8.0f, 0.5f, 8.0f), Vec3d(0.0f, -0.5f, 0.0f));
    HoldTheDoor();
    CharacterController giant;
    giant.Radius = 2.8f;
    giant.Height = 6.0f;
    const EntityId colossus = Character(Vec3d(0.0f, 3.05f, -2.7f), giant);
    Entities.TryGet<MotionRequest>(colossus)->SpeedLimit = 1000.0f;

    for (int tick = 0; tick < 30; ++tick)
        Tick();
    EXPECT_GT(Sets().Stats().BeyondReach, 20u) << "counted every choice";
    EXPECT_EQ(Sets().Stats().ReachRefused, 1u);
    EXPECT_EQ(Sets().Stats().AskedGathers, 0u) << "nothing was gathered for it";
    EXPECT_EQ(Sets().Stats().Builds, 1u);
    EXPECT_EQ(std::ranges::count_if(Lines.Warnings,
                                    [](const std::string& line) { return line.find("more than the 8.0 m") != line.npos; }),
              1);
}

// More triangles stand where only the giant's reach comes than a set may hold, so it stays too large for the door.
TEST_F(StepSetsTest, ReachExceededIsLoggedOnceAtTheStartAndOnceAtTheEnd)
{
    (void)Prop(StoragePartitionId::Default(), Vec3d(8.0f, 0.5f, 8.0f), Vec3d(0.0f, -0.5f, 0.0f));
    constexpr std::size_t boxTriangles = 12;
    for (std::size_t box = 0; box <= LocalCollisionSets::MaxTriangles / boxTriangles; ++box)
        (void)Prop(StoragePartitionId::Default(), Vec3d(0.01f, 0.01f, 0.01f),
                   Vec3d(0.03f * static_cast<float>(box % 20), 1.0f + 0.03f * static_cast<float>(box / 20), -6.5f));
    const auto logged = [&](std::string_view text) {
        return std::ranges::count_if(
            Lines.Warnings, [&](const std::string& line) { return line.find(text) != std::string::npos; });
    };
    HoldTheDoor();
    CharacterController giant;
    giant.Radius = 2.8f;
    giant.Height = 6.0f;
    const EntityId colossus = Character(Vec3d(0.0f, 3.05f, -2.7f), giant);

    for (int tick = 0; tick < 6; ++tick)
        Tick();
    EXPECT_GT(Sets().Stats().BeyondReach, 3u) << "counted every choice";
    EXPECT_EQ(Sets().Stats().ReachRefused, 1u) << "asked for more and did not get it";
    EXPECT_EQ(logged("larger than a local collision set's reach"), 1) << "logged once however long it lasts";
    EXPECT_EQ(logged("Nothing is beyond"), 0);

    Entities.DestroyEntity(colossus);
    Tick();
    Tick();
    Tick();
    EXPECT_EQ(logged("Nothing is beyond"), 1) << "and once when it ends";
    const std::uint64_t counted = Sets().Stats().BeyondReach;
    Tick();
    EXPECT_EQ(Sets().Stats().BeyondReach, counted);
    EXPECT_EQ(logged("larger than a local collision set's reach") + logged("Nothing is beyond"), 2);
}
