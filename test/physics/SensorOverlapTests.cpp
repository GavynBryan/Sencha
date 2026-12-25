#include <gtest/gtest.h>

#include <app/EngineSchedule.h>
#include <app/GameContexts.h>
#include <gameplay_tags/GameplayTagContainer.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <physics/CharacterMover.h>
#include <physics/PhysicsRegistration.h>
#include <physics/PhysicsStepSystem.h>
#include <physics/PhysicsWorld.h>
#include <physics/RigidBodyBinding.h>
#include <physics/SensorOverlapSystem.h>
#include <physics/SensorOverlaps.h>
#include <physics/SensorQueries.h>
#include <physics/components/CharacterController.h>
#include <physics/components/Collider.h>
#include <physics/components/RigidBody.h>
#include <physics/components/SensorFilter.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/transform/TransformComponents.h>

#include <array>
#include <numbers>

namespace
{
constexpr EntityId kSensor{ 10, 2 };
constexpr EntityId kActor{ 20, 3 };
constexpr SensorPair kPair{ kSensor, kActor };

PhysicsBodyId AddSensor(PhysicsWorld& world, Vec3d position = Vec3d::Zero())
{
    BodyDesc body;
    body.Shape = CollisionShape::MakeBox(Vec3d(0.5f, 2.0f, 2.0f));
    body.Position = position;
    body.IsTrigger = true;
    body.Layer = CollisionLayer::Trigger;
    body.UserData = PackEntity(kSensor);
    return world.AddBody(body);
}

void ExpectTransitions(const SensorOverlaps& overlaps, std::initializer_list<SensorTransition> transitions)
{
    ASSERT_EQ(overlaps.Occurrences().size(), transitions.size());
    std::size_t i = 0;
    for (auto transition : transitions)
    {
        EXPECT_EQ(overlaps.Occurrences()[i].Transition, transition);
        EXPECT_EQ(overlaps.Occurrences()[i].Pair, kPair);
        ++i;
    }
}
}

TEST(SensorOverlaps, EnterStayExitAndReentry)
{
    SensorOverlaps overlaps;
    overlaps.Begin();
    ASSERT_TRUE(overlaps.Observe(kPair, true));
    ASSERT_TRUE(overlaps.Observe(kPair, true));
    ASSERT_TRUE(overlaps.Commit(1));
    ExpectTransitions(overlaps, { SensorTransition::Enter });
    EXPECT_EQ(overlaps.Occurrences()[0].Tick, 1u);
    overlaps.Begin();
    ASSERT_TRUE(overlaps.Observe(kPair, true));
    ASSERT_TRUE(overlaps.Commit(2));
    ExpectTransitions(overlaps, { SensorTransition::Stay });
    overlaps.Begin();
    ASSERT_TRUE(overlaps.Commit(3));
    ExpectTransitions(overlaps, { SensorTransition::Exit });
    overlaps.Begin();
    ASSERT_TRUE(overlaps.Observe(kPair, true));
    ASSERT_TRUE(overlaps.Commit(4));
    ExpectTransitions(overlaps, { SensorTransition::Enter });
}

TEST(SensorOverlaps, CrossingPublishesEnterThenExitWithoutOccupancy)
{
    SensorOverlaps overlaps;
    overlaps.Begin();
    ASSERT_TRUE(overlaps.Observe(kPair, false));
    ASSERT_TRUE(overlaps.Commit(1));
    ExpectTransitions(overlaps, { SensorTransition::Enter, SensorTransition::Exit });
    EXPECT_TRUE(overlaps.Pairs().empty());
}

TEST(SensorOverlaps, EndOccupancyWinsOverSweepAndDepartureDoesNotReenter)
{
    SensorOverlaps overlaps;
    overlaps.Begin();
    ASSERT_TRUE(overlaps.Observe(kPair, false));
    ASSERT_TRUE(overlaps.Observe(kPair, true));
    ASSERT_TRUE(overlaps.Commit(1));
    ExpectTransitions(overlaps, { SensorTransition::Enter });
    overlaps.Begin();
    ASSERT_TRUE(overlaps.Observe(kPair, false));
    ASSERT_TRUE(overlaps.Commit(2));
    ExpectTransitions(overlaps, { SensorTransition::Exit });
}

TEST(SensorOverlaps, SortedIndependentOfObservationOrderAndGenerationallySafe)
{
    const std::array pairs{ kPair, SensorPair{ kSensor, { kActor.Index, kActor.Generation + 1 } },
                           SensorPair{ { 2, 1 }, kActor } };
    SensorOverlaps a;
    SensorOverlaps b;
    a.Begin();
    b.Begin();
    for (auto pair : pairs)
        ASSERT_TRUE(a.Observe(pair, true));
    for (auto it = pairs.rbegin(); it != pairs.rend(); ++it)
        ASSERT_TRUE(b.Observe(*it, true));
    ASSERT_TRUE(a.Commit(1));
    ASSERT_TRUE(b.Commit(1));
    ASSERT_EQ(a.Pairs().size(), 3u);
    EXPECT_TRUE(std::equal(a.Pairs().begin(), a.Pairs().end(), b.Pairs().begin(), b.Pairs().end()));
    EXPECT_TRUE(std::is_sorted(a.Pairs().begin(), a.Pairs().end()));
}

TEST(SensorOverlaps, OverflowRejectsWholeSampleWithoutFalseExits)
{
    SensorOverlaps overlaps(1);
    overlaps.Begin();
    ASSERT_TRUE(overlaps.Observe(kPair, true));
    ASSERT_TRUE(overlaps.Commit(1));
    overlaps.Begin();
    ASSERT_TRUE(overlaps.Observe({ kSensor, { 30, 1 } }, true));
    EXPECT_FALSE(overlaps.Observe(kPair, true));
    EXPECT_FALSE(overlaps.Commit(2));
    EXPECT_EQ(overlaps.OverflowCount(), 1u);
    EXPECT_TRUE(overlaps.Occurrences().empty());
    ASSERT_EQ(overlaps.Pairs().size(), 1u);
    EXPECT_EQ(overlaps.Pairs()[0], kPair);
    overlaps.Begin();
    ASSERT_TRUE(overlaps.Observe(kPair, true));
    ASSERT_TRUE(overlaps.Commit(3));
    ExpectTransitions(overlaps, { SensorTransition::Stay });
}

TEST(SensorOverlaps, TeardownForgetsWithoutGameplayExit)
{
    SensorOverlaps overlaps;
    overlaps.Begin();
    ASSERT_TRUE(overlaps.Observe(kPair, true));
    ASSERT_TRUE(overlaps.Commit(1));
    overlaps.ForgetIf([](SensorPair pair) { return pair.Sensor == kSensor; });
    EXPECT_TRUE(overlaps.Occurrences().empty());
    overlaps.Begin();
    ASSERT_TRUE(overlaps.Commit(2));
    EXPECT_TRUE(overlaps.Occurrences().empty());
}

TEST(SensorPhysics, CharacterVirtualEntersStaysAndLeavesWithoutSensorBlocking)
{
    PhysicsWorld world;
    ASSERT_TRUE(AddSensor(world).IsValid());
    CharacterMover mover(world, CharacterMoverConfig{}, Vec3d(-2, 0, 0));
    SensorOverlaps overlaps;
    overlaps.Begin();
    mover.ObserveSensors(kActor, overlaps);
    ASSERT_TRUE(overlaps.Commit(0));
    EXPECT_TRUE(overlaps.Occurrences().empty());
    CharacterMoveRequest move(Gravity{}.Acceleration(), Vec3d::Up());
    move.DeltaSeconds = 0.1f;
    move.Velocity = Vec3d(20, 0, 0);
    (void)mover.Move(move);
    overlaps.Begin();
    mover.ObserveSensors(kActor, overlaps);
    ASSERT_TRUE(overlaps.Commit(1));
    ExpectTransitions(overlaps, { SensorTransition::Enter });
    overlaps.Begin();
    mover.ObserveSensors(kActor, overlaps);
    ASSERT_TRUE(overlaps.Commit(2));
    ExpectTransitions(overlaps, { SensorTransition::Stay });
    (void)mover.Move(move);
    overlaps.Begin();
    mover.ObserveSensors(kActor, overlaps);
    ASSERT_TRUE(overlaps.Commit(3));
    ExpectTransitions(overlaps, { SensorTransition::Exit });
    EXPECT_GT(mover.GetPosition().X, 1.5f);
}

TEST(SensorPhysics, FastCharacterCrossingIsObserved)
{
    PhysicsWorld world;
    ASSERT_TRUE(AddSensor(world).IsValid());
    CharacterMover mover(world, CharacterMoverConfig{}, Vec3d(-5, 0, 0));
    CharacterMoveRequest move(Gravity{}.Acceleration(), Vec3d::Up());
    move.DeltaSeconds = 0.1f;
    move.Velocity = Vec3d(100, 0, 0);
    (void)mover.Move(move);
    SensorOverlaps overlaps;
    overlaps.Begin();
    mover.ObserveSensors(kActor, overlaps);
    ASSERT_TRUE(overlaps.Commit(1));
    ExpectTransitions(overlaps, { SensorTransition::Enter, SensorTransition::Exit });
}

TEST(SensorPhysics, TeleportSamplesDestinationWithoutSweepingSkippedSpace)
{
    PhysicsWorld world;
    ASSERT_TRUE(AddSensor(world).IsValid());
    CharacterMover mover(world, CharacterMoverConfig{}, Vec3d(-5, 0, 0));
    mover.SetPosition(Vec3d(5, 0, 0));
    SensorOverlaps overlaps;
    overlaps.Begin();
    mover.ObserveSensors(kActor, overlaps);
    ASSERT_TRUE(overlaps.Commit(1));
    EXPECT_TRUE(overlaps.Occurrences().empty());
    mover.SetPosition(Vec3d::Zero());
    overlaps.Begin();
    mover.ObserveSensors(kActor, overlaps);
    ASSERT_TRUE(overlaps.Commit(2));
    ExpectTransitions(overlaps, { SensorTransition::Enter });
}

TEST(SensorPhysics, RigidBodyOverlapAndFastCrossingUseRetainedShape)
{
    PhysicsWorld world;
    ASSERT_TRUE(AddSensor(world).IsValid());
    BodyDesc desc;
    desc.Motion = BodyMotion::Kinematic;
    desc.Shape = CollisionShape::MakeSphere(0.25f);
    desc.UserData = PackEntity(kActor);
    const auto body = world.AddBody(desc);
    ASSERT_TRUE(body.IsValid());
    SensorOverlaps overlaps;
    overlaps.Begin();
    world.ObserveSensors(overlaps);
    ASSERT_TRUE(overlaps.Commit(1));
    ExpectTransitions(overlaps, { SensorTransition::Enter });
    world.SetBodyTransform(body, Vec3d(5, 0, 0), Quatf::Identity());
    overlaps.Begin();
    world.ObserveSensors(overlaps);
    ASSERT_TRUE(overlaps.Commit(2));
    ExpectTransitions(overlaps, { SensorTransition::Exit });
    world.SetBodyTransform(body, Vec3d(-5, 0, 0), Quatf::Identity());
    overlaps.Begin();
    world.ObserveSensors(overlaps);
    ASSERT_TRUE(overlaps.Commit(3));
    ExpectTransitions(overlaps, { SensorTransition::Enter, SensorTransition::Exit });
}

TEST(SensorPhysics, OrientedSensorUsesItsShapeRatherThanItsWorldAabb)
{
    PhysicsWorld world;
    BodyDesc sensor;
    sensor.Shape = CollisionShape::MakeBox(Vec3d(3, 2, 0.2f));
    sensor.Rotation = Quatf::FromAxisAngle(Vec3d(0, 1, 0), std::numbers::pi_v<float> / 4);
    sensor.IsTrigger = true;
    sensor.Layer = CollisionLayer::Trigger;
    sensor.UserData = PackEntity(kSensor);
    ASSERT_TRUE(world.AddBody(sensor).IsValid());
    CharacterMover mover(world, CharacterMoverConfig{}, Vec3d(1.5f, 0, 1.5f));
    SensorOverlaps overlaps;
    overlaps.Begin();
    mover.ObserveSensors(kActor, overlaps);
    ASSERT_TRUE(overlaps.Commit(1));
    EXPECT_TRUE(overlaps.Pairs().empty());
    mover.SetPosition(sensor.Rotation.RotateVector(Vec3d(1.5f, 0, 0)));
    overlaps.Begin();
    mover.ObserveSensors(kActor, overlaps);
    ASSERT_TRUE(overlaps.Commit(2));
    ExpectTransitions(overlaps, { SensorTransition::Enter });
}

TEST(SensorPhysics, SolidGeometryAndStaticBodiesDoNotProduceSensorPairs)
{
    PhysicsWorld world;
    BodyDesc solid;
    solid.Layer = CollisionLayer::Static;
    solid.UserData = PackEntity(kSensor);
    const auto body = world.AddBody(solid);
    ASSERT_TRUE(body.IsValid());
    CharacterMover mover(world, CharacterMoverConfig{}, Vec3d::Zero());
    SensorOverlaps overlaps;
    overlaps.Begin();
    mover.ObserveSensors(kActor, overlaps);
    world.ObserveSensors(overlaps);
    ASSERT_TRUE(overlaps.Commit(1));
    EXPECT_TRUE(overlaps.Occurrences().empty());
}

namespace
{
class SensorScheduleTest : public testing::Test
{
protected:
    SensorScheduleTest()
    {
        Entities.RegisterComponent<LocalTransform>();
        Entities.RegisterComponent<PersistentIdComponent>();
        Entities.RegisterComponent<GameplayTagContainer>();
        RegisterPhysicsComponents(Entities);
        RegisterPhysics(Schedule);
        Partitions.Add(StoragePartitionId::Default());
        Partitions.Add(StoragePartitionId{ 1 });
        Schedule.Init();
    }

    EntityId Spawn(bool sensor, StoragePartitionId partition = StoragePartitionId::Default())
    {
        const EntityId entity = Entities.CreateEntity(partition);
        Entities.AddComponent<LocalTransform>(entity, LocalTransform{});
        if (sensor)
            Entities.AddComponent<Collider>(entity, Collider{ .IsTrigger = true });
        else
            Entities.AddComponent<CharacterController>(entity, CharacterController{});
        return entity;
    }

    const SensorOverlaps& Tick()
    {
        PhysicsContext context{ Config, Runtime, { 1.0 / 60.0, ++TickIndex }, Entities, Partitions, nullptr };
        Schedule.RunPhysics(context);
        return Entities.GetResource<SensorOverlaps>();
    }

    static void ExpectOne(const SensorOverlaps& overlaps, SensorPair pair, SensorTransition transition)
    {
        ASSERT_EQ(overlaps.Occurrences().size(), 1u);
        EXPECT_EQ(overlaps.Occurrences()[0].Pair, pair);
        EXPECT_EQ(overlaps.Occurrences()[0].Transition, transition);
    }

    void LeavePhysics(StoragePartitionId partition,
                      ZoneResidencyChangeKind kind = ZoneResidencyChangeKind::ParticipationChanged)
    {
        ZoneParticipation active;
        active.Physics = true;
        const ZoneResidencyChange change{ kind, ZoneId{ 1 }, partition, active, ZoneParticipation{} };
        ZoneResidencyContext context{ Config, Entities, std::span(&change, 1) };
        Schedule.RunZoneResidency(context);
        Partitions.Remove(partition);
    }

    EngineConfig Config;
    RuntimeFrameLoop Runtime;
    World Entities;
    EngineSchedule Schedule;
    StoragePartitionSet Partitions;
    std::uint64_t TickIndex = 0;
};
}

TEST_F(SensorScheduleTest, MultipleCharactersAreIndependentAndADestroyedOneExits)
{
    const auto sensor = Spawn(true);
    const auto a = Spawn(false);
    const auto b = Spawn(false);
    ASSERT_EQ(Tick().Pairs().size(), 2u);
    Entities.DestroyEntity(a);
    const auto& overlaps = Tick();
    ASSERT_EQ(overlaps.Occurrences().size(), 2u);
    for (const SensorOccurrence& occurrence : overlaps.Occurrences())
        EXPECT_EQ(occurrence.Transition,
                  occurrence.Pair.Activator == b ? SensorTransition::Stay : SensorTransition::Exit);
    Entities.DestroyEntity(sensor);
    EXPECT_TRUE(Tick().Occurrences().empty());
    EXPECT_TRUE(Entities.GetResource<SensorOverlaps>().Pairs().empty());
}

TEST_F(SensorScheduleTest, WhatStaysInsideWhileItsZoneSleepsDoesNotEnterAgain)
{
    const auto sensor = Spawn(true, StoragePartitionId{ 1 });
    const auto actor = Spawn(false);
    (void)Tick();
    ASSERT_EQ(Tick().Pairs().size(), 1u);
    LeavePhysics(StoragePartitionId{ 1 });
    EXPECT_TRUE(Entities.GetResource<SensorOverlaps>().Pairs().empty());
    EXPECT_TRUE(Entities.GetResource<SensorOverlaps>().Occurrences().empty());
    EXPECT_TRUE(Tick().Occurrences().empty());
    Partitions.Add(StoragePartitionId{ 1 });
    const auto& overlaps = Tick();
    ASSERT_EQ(overlaps.Occurrences().size(), 1u);
    EXPECT_EQ(overlaps.Occurrences()[0].Pair, (SensorPair{ sensor, actor }));
    EXPECT_EQ(overlaps.Occurrences()[0].Transition, SensorTransition::Stay);
    EXPECT_TRUE(overlaps.Seeds().empty());
}

TEST_F(SensorScheduleTest, ADetachingZonesPairsAreStillThereForItsCapture)
{
    const auto sensor = Spawn(true, StoragePartitionId{ 1 });
    const auto actor = Spawn(false);
    (void)Tick();
    (void)Tick();
    LeavePhysics(StoragePartitionId{ 1 }, ZoneResidencyChangeKind::Detaching);
    const auto& overlaps = Entities.GetResource<SensorOverlaps>();
    ASSERT_EQ(overlaps.Heard().size(), 1u);
    EXPECT_EQ(overlaps.Heard()[0], (SensorPair{ sensor, actor }));
}

TEST_F(SensorScheduleTest, AnOccupantWhoseOwnZoneUnloadsExits)
{
    const auto sensor = Spawn(true);
    const auto actor = Spawn(false, StoragePartitionId{ 1 });
    (void)Tick();
    (void)Tick();
    LeavePhysics(StoragePartitionId{ 1 }, ZoneResidencyChangeKind::Detaching);
    Entities.DestroyEntity(actor);
    ExpectOne(Tick(), { sensor, actor }, SensorTransition::Exit);
    EXPECT_TRUE(Tick().Occurrences().empty());
}

TEST_F(SensorScheduleTest, AnOccupantWhoseZoneSleptAndThenUnloadedExits)
{
    const auto sensor = Spawn(true);
    const auto actor = Spawn(false, StoragePartitionId{ 1 });
    (void)Tick();
    (void)Tick();
    LeavePhysics(StoragePartitionId{ 1 });
    EXPECT_TRUE(Tick().Occurrences().empty());
    Entities.DestroyEntity(actor);
    ExpectOne(Tick(), { sensor, actor }, SensorTransition::Exit);
}

TEST_F(SensorScheduleTest, AnExitNotYetHeardWhenItsZoneSleepsIsPublishedAgain)
{
    const auto sensor = Spawn(true, StoragePartitionId{ 1 });
    const auto actor = Spawn(false);
    (void)Tick();
    auto& movers = Schedule.Get<PhysicsStepSystem>()->GetCharacterMovers();
    ASSERT_TRUE(movers.SetPosition(Entities, actor, Vec3d(20.0f, 0.0f, 0.0f)));
    ExpectOne(Tick(), { sensor, actor }, SensorTransition::Exit);
    LeavePhysics(StoragePartitionId{ 1 });
    EXPECT_TRUE(Tick().Occurrences().empty());
    Partitions.Add(StoragePartitionId{ 1 });
    ExpectOne(Tick(), { sensor, actor }, SensorTransition::Exit);
}

TEST_F(SensorScheduleTest, AnOccupantThatLosesItsMoverExits)
{
    const auto sensor = Spawn(true);
    const auto actor = Spawn(false);
    (void)Tick();
    Entities.RemoveComponent<CharacterController>(actor);
    ExpectOne(Tick(), { sensor, actor }, SensorTransition::Exit);
}

TEST_F(SensorScheduleTest, AnOccupantThatLosesItsMoverWhileTheSensorSleepsExits)
{
    const auto sensor = Spawn(true, StoragePartitionId{ 1 });
    const auto actor = Spawn(false);
    (void)Tick();
    (void)Tick();
    LeavePhysics(StoragePartitionId{ 1 });
    Entities.RemoveComponent<CharacterController>(actor);
    EXPECT_TRUE(Tick().Occurrences().empty());
    Partitions.Add(StoragePartitionId{ 1 });
    ExpectOne(Tick(), { sensor, actor }, SensorTransition::Exit);
}

TEST_F(SensorScheduleTest, AnOccupantWithAnIdIsAwaitedWhenItsZoneUnloadsWithoutItsSensor)
{
    const auto sensor = Spawn(true);
    const auto actor = Spawn(false, StoragePartitionId{ 1 });
    Entities.AddComponent<PersistentIdComponent>(sensor, PersistentIdComponent{ PersistentEntityId{ 7 } });
    Entities.AddComponent<PersistentIdComponent>(actor, PersistentIdComponent{ PersistentEntityId{ 8 } });
    (void)Tick();
    (void)Tick();
    LeavePhysics(StoragePartitionId{ 1 });
    LeavePhysics(StoragePartitionId{ 1 }, ZoneResidencyChangeKind::Detaching);
    Entities.DestroyEntity(actor);
    const auto& overlaps = Tick();
    EXPECT_TRUE(overlaps.Occurrences().empty());
    EXPECT_TRUE(overlaps.Seeds().empty());
    ASSERT_EQ(overlaps.Awaited().size(), 1u);
    EXPECT_EQ(overlaps.Awaited()[0], (SensorSeed{ PersistentEntityId{ 7 }, PersistentEntityId{ 8 } }));
}

TEST_F(SensorScheduleTest, ASensorWithoutItsColliderReportsWhatLeftOnceItSensesAgain)
{
    const auto sensor = Spawn(true);
    const auto actor = Spawn(false);
    (void)Tick();
    (void)Tick();
    Entities.RemoveComponent<Collider>(sensor);
    EXPECT_TRUE(Tick().Occurrences().empty());
    Entities.DestroyEntity(actor);
    EXPECT_TRUE(Tick().Occurrences().empty());
    Entities.AddComponent<Collider>(sensor, Collider{ .IsTrigger = true });
    ExpectOne(Tick(), { sensor, actor }, SensorTransition::Exit);
}

TEST_F(SensorScheduleTest, ASensorThatIsDestroyedReportsNothing)
{
    const auto sensor = Spawn(true);
    (void)Spawn(false);
    (void)Tick();
    Entities.DestroyEntity(sensor);
    EXPECT_TRUE(Tick().Occurrences().empty());
    EXPECT_TRUE(Entities.GetResource<SensorOverlaps>().Seeds().empty());
}

class FilteredSensorTest : public SensorScheduleTest
{
protected:
    EntityId SpawnFiltered(SensorFilter filter, StoragePartitionId partition = StoragePartitionId::Default())
    {
        const EntityId sensor = Spawn(true, partition);
        Entities.AddComponent<SensorFilter>(sensor, filter);
        return sensor;
    }

    EntityId SpawnTagged(std::initializer_list<GameplayTagId> tags,
                         StoragePartitionId partition = StoragePartitionId::Default())
    {
        const EntityId entity = Spawn(false, partition);
        GameplayTagContainer held;
        for (const GameplayTagId tag : tags)
            held.Grant(tag);
        Entities.AddComponent<GameplayTagContainer>(entity, held);
        return entity;
    }

    GameplayTagRegistry& Tags = Entities.AddResource<GameplayTagRegistry>();
    GameplayTagId Friend = *Tags.RegisterTag("Side.Friend");
    GameplayTagId Foe = *Tags.RegisterTag("Side.Foe");
    GameplayTagId FoeFlying = *Tags.RegisterTag("Side.Foe.Flying");
    GameplayTagId Side = Tags.FindTag("Side");
    GameplayTagId Down = *Tags.RegisterTag("State.Down");
};

TEST_F(FilteredSensorTest, OnlyWhatCarriesTheTagOrOneBeneathItEnters)
{
    const EntityId sensor = SpawnFiltered({ .Only = Foe });
    const EntityId foe = SpawnTagged({ Foe });
    const EntityId flying = SpawnTagged({ FoeFlying });
    (void)SpawnTagged({ Friend });
    (void)Spawn(false);
    const SensorOverlaps& overlaps = Tick();
    ASSERT_EQ(overlaps.Pairs().size(), 2u);
    EXPECT_EQ(overlaps.Pairs()[0], (SensorPair{ sensor, foe }));
    EXPECT_EQ(overlaps.Pairs()[1], (SensorPair{ sensor, flying }));
    EXPECT_EQ(overlaps.Occurrences().size(), 2u);
}

TEST_F(FilteredSensorTest, WhatCarriesTheExceptedTagDoesNotEnterThoughOnlyNamesIt)
{
    const EntityId sensor = SpawnFiltered({ .Only = Side, .Except = Friend });
    const EntityId foe = SpawnTagged({ Foe });
    (void)SpawnTagged({ Friend });
    ExpectOne(Tick(), { sensor, foe }, SensorTransition::Enter);
}

TEST_F(FilteredSensorTest, AnExceptedTagAloneLetsInTheUntagged)
{
    const EntityId sensor = SpawnFiltered({ .Except = Friend });
    const EntityId bare = Spawn(false);
    (void)SpawnTagged({ Friend });
    ExpectOne(Tick(), { sensor, bare }, SensorTransition::Enter);
}

TEST_F(FilteredSensorTest, AnEmptyFilterLetsInEverything)
{
    const EntityId sensor = SpawnFiltered({});
    const EntityId bare = Spawn(false);
    ExpectOne(Tick(), { sensor, bare }, SensorTransition::Enter);
}

TEST_F(FilteredSensorTest, AnOccupantExitsWhenItsTagsStopMatchingAndEntersWhenTheyMatchAgain)
{
    const EntityId sensor = SpawnFiltered({ .Only = Foe, .Except = Down });
    const EntityId foe = SpawnTagged({ Foe });
    ExpectOne(Tick(), { sensor, foe }, SensorTransition::Enter);
    Entities.TryGet<GameplayTagContainer>(foe)->Grant(Down);
    ExpectOne(Tick(), { sensor, foe }, SensorTransition::Exit);
    EXPECT_TRUE(Tick().Occurrences().empty());
    Entities.TryGet<GameplayTagContainer>(foe)->Revoke(Down);
    ExpectOne(Tick(), { sensor, foe }, SensorTransition::Enter);
    Entities.TryGet<GameplayTagContainer>(foe)->Revoke(Foe);
    ExpectOne(Tick(), { sensor, foe }, SensorTransition::Exit);
}

TEST_F(FilteredSensorTest, ADestroyedOccupantExitsAndOneNeverLetInDoesNot)
{
    const EntityId sensor = SpawnFiltered({ .Only = Foe });
    const EntityId foe = SpawnTagged({ Foe });
    const EntityId bystander = SpawnTagged({ Friend });
    ExpectOne(Tick(), { sensor, foe }, SensorTransition::Enter);
    Entities.DestroyEntity(foe);
    Entities.DestroyEntity(bystander);
    ExpectOne(Tick(), { sensor, foe }, SensorTransition::Exit);
}

TEST_F(FilteredSensorTest, WhatStopsMatchingWhileTheSensorSleepsExitsWhenItWakes)
{
    const StoragePartitionId zone{ 1 };
    const EntityId sensor = SpawnFiltered({ .Only = Foe }, zone);
    const EntityId foe = SpawnTagged({ Foe });
    (void)Tick();
    (void)Tick();
    LeavePhysics(zone);
    (void)Tick();
    Entities.TryGet<GameplayTagContainer>(foe)->Revoke(Foe);
    Partitions.Add(zone);
    ExpectOne(Tick(), { sensor, foe }, SensorTransition::Exit);
}

TEST_F(FilteredSensorTest, WhoAnOlderSaveHadInsideExitsIfTheFilterKeepsThemOut)
{
    const EntityId sensor = SpawnFiltered({ .Only = Foe });
    const EntityId kept = SpawnTagged({ Foe });
    const EntityId bystander = SpawnTagged({ Friend });
    SensorOverlaps& restored = Entities.AddResource<SensorOverlaps>();
    restored.Seed({ sensor, kept });
    restored.Seed({ sensor, bystander });
    const SensorOverlaps& overlaps = Tick();
    ASSERT_EQ(overlaps.Occurrences().size(), 2u);
    for (const SensorOccurrence& occurrence : overlaps.Occurrences())
        EXPECT_EQ(occurrence.Transition,
                  occurrence.Pair.Activator == kept ? SensorTransition::Stay : SensorTransition::Exit);
}

TEST_F(FilteredSensorTest, OccupantsAreCountedByTagOrAllTogether)
{
    const EntityId sensor = Spawn(true);
    (void)SpawnTagged({ FoeFlying });
    (void)SpawnTagged({ Foe });
    const EntityId friendly = SpawnTagged({ Friend });
    (void)Spawn(false);
    const SensorQueries queries(Entities);
    EXPECT_EQ(queries.Occupants(sensor).Status(), AuthoredQueryStatus::NotYetKnown) << "nothing has sampled";
    (void)Tick();
    EXPECT_EQ(queries.Occupants(sensor).Value(), 4);
    EXPECT_EQ(queries.Occupants(sensor, Foe).Value(), 2) << "one carries a tag beneath it";
    EXPECT_EQ(queries.Occupants(sensor, Down).Value(), 0);
    Entities.DestroyEntity(friendly);
    EXPECT_EQ(queries.Occupants(sensor).Value(), 3) << "the dead count nowhere, sampled again or not";
    EXPECT_EQ(queries.Occupants(friendly).Status(), AuthoredQueryStatus::Unavailable);
    EXPECT_EQ(queries.Occupants(Spawn(false)).Status(), AuthoredQueryStatus::Unavailable) << "it is no sensor";
}

TEST_F(FilteredSensorTest, OccupantsAreNotKnownWhileTheSensorSleepsOrSomeoneInsideDoes)
{
    constexpr StoragePartitionId kZone{ 1 };
    const EntityId sensor = Spawn(true, kZone);
    const EntityId awake = Spawn(true);
    (void)SpawnTagged({ Foe }, kZone);
    (void)Tick();
    (void)Tick();
    LeavePhysics(kZone);
    (void)Tick();
    const SensorQueries queries(Entities);
    EXPECT_EQ(queries.Occupants(sensor).Status(), AuthoredQueryStatus::NotYetKnown);
    EXPECT_EQ(queries.Occupants(awake).Status(), AuthoredQueryStatus::NotYetKnown) << "one inside it sleeps";
    EXPECT_EQ(queries.Occupants(awake, Friend).Value(), 0) << "and it carries no such tag";
    Partitions.Add(kZone);
    (void)Tick();
    EXPECT_EQ(queries.Occupants(sensor).Value(), 1);
    EXPECT_EQ(queries.Occupants(awake).Value(), 1);
}

TEST_F(SensorScheduleTest, OccupantsAreNotKnownWhileALoadedOneIsAwaited)
{
    const EntityId sensor = Spawn(true);
    Entities.AddComponent<PersistentIdComponent>(sensor, { PersistentEntityId{ 5 } });
    (void)Tick();
    const SensorSeed awaited{ PersistentEntityId{ 5 }, PersistentEntityId{ 6 } };
    SensorOverlaps& overlaps = Entities.GetResource<SensorOverlaps>();
    overlaps.Await(std::span(&awaited, 1));
    const SensorQueries queries(Entities);
    EXPECT_EQ(queries.Occupants(sensor).Status(), AuthoredQueryStatus::NotYetKnown);
    overlaps.ForgetAwaitedIf([](const SensorSeed&) { return true; });
    EXPECT_EQ(queries.Occupants(sensor).Value(), 0);
}

TEST_F(FilteredSensorTest, AnOccupantWhoseOwnZoneUnloadsExits)
{
    const StoragePartitionId zone{ 1 };
    const EntityId sensor = SpawnFiltered({ .Only = Foe });
    const EntityId foe = SpawnTagged({ Foe }, zone);
    ExpectOne(Tick(), { sensor, foe }, SensorTransition::Enter);
    (void)Tick();
    LeavePhysics(zone, ZoneResidencyChangeKind::Detaching);
    Entities.DestroyEntity(foe);
    ExpectOne(Tick(), { sensor, foe }, SensorTransition::Exit);
}

TEST_F(SensorScheduleTest, EachOccupantThatWillNotBeBackExitsWithNoActivator)
{
    const auto sensor = Spawn(true);
    auto& overlaps = Entities.AddResource<SensorOverlaps>();
    overlaps.Seed({ sensor, EntityId{} });
    overlaps.Seed({ sensor, EntityId{} });
    (void)Tick();
    ASSERT_EQ(overlaps.Occurrences().size(), 2u);
    for (const SensorOccurrence& occurrence : overlaps.Occurrences())
    {
        EXPECT_EQ(occurrence.Pair, (SensorPair{ sensor, EntityId{} }));
        EXPECT_EQ(occurrence.Transition, SensorTransition::Exit);
    }
    EXPECT_TRUE(Tick().Occurrences().empty());
}

TEST_F(SensorScheduleTest, AnOccupantDestroyedAsItsSensorFallsAsleepExitsWhenItWakes)
{
    const auto sensor = Spawn(true, StoragePartitionId{ 1 });
    const auto actor = Spawn(false, StoragePartitionId{ 1 });
    (void)Tick();
    ASSERT_EQ(Tick().Pairs().size(), 1u);
    Entities.DestroyEntity(actor);
    LeavePhysics(StoragePartitionId{ 1 });
    EXPECT_TRUE(Tick().Occurrences().empty());
    Partitions.Add(StoragePartitionId{ 1 });
    ExpectOne(Tick(), { sensor, actor }, SensorTransition::Exit);
}

TEST_F(SensorScheduleTest, AnOccupantWhoseZoneSleptDoesNotEnterAnAwakeSensorAgain)
{
    const auto sensor = Spawn(true);
    const auto actor = Spawn(false, StoragePartitionId{ 1 });
    (void)Tick();
    (void)Tick();
    LeavePhysics(StoragePartitionId{ 1 });
    EXPECT_TRUE(Tick().Occurrences().empty());
    Partitions.Add(StoragePartitionId{ 1 });
    const auto& overlaps = Tick();
    ASSERT_EQ(overlaps.Occurrences().size(), 1u);
    EXPECT_EQ(overlaps.Occurrences()[0].Pair, (SensorPair{ sensor, actor }));
    EXPECT_EQ(overlaps.Occurrences()[0].Transition, SensorTransition::Stay);
}

TEST_F(SensorScheduleTest, ASeedOutlastsItsZoneFallingAsleepBeforeASampleSeesIt)
{
    const auto sensor = Spawn(true, StoragePartitionId{ 1 });
    const auto actor = Spawn(false, StoragePartitionId{ 1 });
    Entities.AddResource<SensorOverlaps>().Seed(SensorPair{ sensor, actor });
    LeavePhysics(StoragePartitionId{ 1 });
    EXPECT_EQ(Entities.GetResource<SensorOverlaps>().Seeds().size(), 1u);
}

TEST_F(SensorScheduleTest, WhatLeavesWhileItsZoneSleepsExitsWhenItWakes)
{
    const auto sensor = Spawn(true, StoragePartitionId{ 1 });
    const auto actor = Spawn(false);
    (void)Tick();
    ASSERT_EQ(Tick().Pairs().size(), 1u);
    LeavePhysics(StoragePartitionId{ 1 });
    auto& movers = Schedule.Get<PhysicsStepSystem>()->GetCharacterMovers();
    ASSERT_TRUE(movers.SetPosition(Entities, actor, Vec3d(20.0f, 0.0f, 0.0f)));
    (void)Tick();
    Partitions.Add(StoragePartitionId{ 1 });
    ExpectOne(Tick(), { sensor, actor }, SensorTransition::Exit);
    EXPECT_TRUE(Entities.GetResource<SensorOverlaps>().Seeds().empty());
    ASSERT_TRUE(movers.SetPosition(Entities, actor, Vec3d::Zero()));
    const auto& overlaps = Tick();
    ASSERT_EQ(overlaps.Occurrences().size(), 1u);
    EXPECT_EQ(overlaps.Occurrences()[0].Pair, (SensorPair{ sensor, actor }));
    EXPECT_EQ(overlaps.Occurrences()[0].Transition, SensorTransition::Enter);
}

TEST_F(SensorScheduleTest, AnEnterNotYetHeardWhenItsZoneSleepsIsPublishedAgain)
{
    const auto sensor = Spawn(true, StoragePartitionId{ 1 });
    const auto actor = Spawn(false);
    ASSERT_EQ(Tick().Occurrences().size(), 1u);
    LeavePhysics(StoragePartitionId{ 1 });
    EXPECT_TRUE(Tick().Occurrences().empty());
    Partitions.Add(StoragePartitionId{ 1 });
    const auto& overlaps = Tick();
    ASSERT_EQ(overlaps.Occurrences().size(), 1u);
    EXPECT_EQ(overlaps.Occurrences()[0].Pair, (SensorPair{ sensor, actor }));
    EXPECT_EQ(overlaps.Occurrences()[0].Transition, SensorTransition::Enter);
}

// A load seeds what was inside a sensor as soon as both ends are alive, which can be before their zone
// joins the frame's physics; the seed waits for the first sample that can see the pair.
TEST_F(SensorScheduleTest, ASeedWaitsForItsZoneToJoinPhysicsAndIsThenEstablishedWithoutAnEnter)
{
    const auto sensor = Spawn(true, StoragePartitionId{ 1 });
    const auto actor = Spawn(false, StoragePartitionId{ 1 });
    Entities.AddResource<SensorOverlaps>().Seed(SensorPair{ sensor, actor });
    Partitions.Remove(StoragePartitionId{ 1 });
    EXPECT_TRUE(Tick().Occurrences().empty());
    EXPECT_EQ(Entities.GetResource<SensorOverlaps>().Seeds().size(), 1u) << "the seed went before its zone had physics";

    Partitions.Add(StoragePartitionId{ 1 });
    const auto& overlaps = Tick();
    ASSERT_EQ(overlaps.Occurrences().size(), 1u);
    EXPECT_EQ(overlaps.Occurrences()[0].Pair, (SensorPair{ sensor, actor }));
    EXPECT_EQ(overlaps.Occurrences()[0].Transition, SensorTransition::Stay);
    EXPECT_TRUE(overlaps.Seeds().empty());
}

TEST_F(SensorScheduleTest, StaticSensorRelocationFollowsAuthoredTransform)
{
    const auto sensor = Spawn(true);
    (void)Spawn(false);
    ASSERT_EQ(Tick().Pairs().size(), 1u);
    Entities.TryGet<LocalTransform>(sensor)->Value.Position = Vec3d(10, 0, 0);
    const auto& departure = Tick();
    ASSERT_EQ(departure.Occurrences().size(), 1u);
    EXPECT_EQ(departure.Occurrences()[0].Transition, SensorTransition::Exit);
    Entities.TryGet<LocalTransform>(sensor)->Value.Position = Vec3d::Zero();
    const auto& arrival = Tick();
    ASSERT_EQ(arrival.Occurrences().size(), 1u);
    EXPECT_EQ(arrival.Occurrences()[0].Transition, SensorTransition::Enter);
}

TEST_F(SensorScheduleTest, SensorPoseUsesThisTicksParentTransform)
{
    Entities.RegisterComponent<WorldTransform>();
    Entities.RegisterComponent<Parent>();
    const auto parent = Entities.CreateEntity();
    Entities.AddComponent<LocalTransform>(parent, LocalTransform{});
    Entities.AddComponent<WorldTransform>(parent, WorldTransform{});
    const auto sensor = Spawn(true);
    Entities.AddComponent<WorldTransform>(sensor, WorldTransform{});
    Entities.AddComponent<Parent>(sensor, Parent{ parent });
    (void)Spawn(false);
    ASSERT_EQ(Tick().Pairs().size(), 1u);
    Entities.TryGet<LocalTransform>(parent)->Value.Position = Vec3d(10, 0, 0);
    const auto& departure = Tick();
    ASSERT_EQ(departure.Occurrences().size(), 1u);
    EXPECT_EQ(departure.Occurrences()[0].Transition, SensorTransition::Exit);
}

namespace
{
PhysicsBodyId AddActor(PhysicsWorld& world, Vec3d position, BodyMotion motion = BodyMotion::Dynamic)
{
    BodyDesc desc;
    desc.Position = position;
    desc.Motion = motion;
    desc.Shape = CollisionShape::MakeSphere(0.25f);
    desc.GravityScale = 0;
    desc.LinearDamping = 0;
    desc.UserData = PackEntity(kActor);
    return world.AddBody(desc);
}

void Sample(PhysicsWorld& world, SensorOverlaps& overlaps, std::uint64_t tick)
{
    overlaps.Begin();
    world.ObserveSensors(overlaps);
    ASSERT_TRUE(overlaps.Commit(tick));
}
}

TEST(SensorPhysics, IntegratedDynamicTraversalPublishesLifecycle)
{
    PhysicsWorld world;
    ASSERT_TRUE(AddSensor(world).IsValid());
    const auto actor = AddActor(world, Vec3d(-2, 0, 0));
    world.SetLinearVelocity(actor, Vec3d(20, 0, 0));
    SensorOverlaps overlaps;
    Sample(world, overlaps, 0);
    EXPECT_TRUE(overlaps.Occurrences().empty());
    world.Step(0.1f);
    Sample(world, overlaps, 1);
    ExpectTransitions(overlaps, { SensorTransition::Enter });
    world.SetLinearVelocity(actor, Vec3d::Zero());
    world.Step(0.1f);
    Sample(world, overlaps, 2);
    ExpectTransitions(overlaps, { SensorTransition::Stay });
    world.SetLinearVelocity(actor, Vec3d(20, 0, 0));
    world.Step(0.1f);
    Sample(world, overlaps, 3);
    ExpectTransitions(overlaps, { SensorTransition::Exit });
}

TEST(SensorPhysics, DrivenPoseTeleportSkipsSpaceButKeepsDestinationOccupancy)
{
    PhysicsWorld world;
    ASSERT_TRUE(AddSensor(world).IsValid());
    const auto actor = AddActor(world, Vec3d(-5, 0, 0));
    DrivenPoseConstraintDesc desc;
    desc.Follower = actor;
    const auto constraint = world.AddDrivenPoseConstraint(desc);
    ASSERT_TRUE(constraint.IsValid());
    SensorOverlaps overlaps;
    Sample(world, overlaps, 0);
    for (auto [position, expected] : std::array{
             std::pair{ Vec3d(5, 0, 0), std::vector<SensorTransition>{} },
             std::pair{ Vec3d::Zero(), std::vector{ SensorTransition::Enter } },
             std::pair{ Vec3d(-5, 0, 0), std::vector{ SensorTransition::Exit } } })
    {
        world.SetDrivenPoseTarget(constraint, {
            .WorldFrame = { position, Quatf::Identity() }, .Teleported = true });
        world.Step(1.0f / 60);
        Sample(world, overlaps, 1);
        ASSERT_EQ(overlaps.Occurrences().size(), expected.size());
        for (std::size_t i = 0; i < expected.size(); ++i)
            EXPECT_EQ(overlaps.Occurrences()[i].Transition, expected[i]);
    }
}

TEST_F(SensorScheduleTest, DynamicSensorDoesNotFollowAuthoredPoseWrites)
{
    const auto sensor = Spawn(true);
    Entities.AddComponent<RigidBody>(sensor, RigidBody{ .Motion = BodyMotion::Dynamic, .GravityScale = 0 });
    const auto actor = Spawn(false);
    ASSERT_EQ(Tick().Pairs().size(), 1u);
    Entities.TryGet<LocalTransform>(sensor)->Value.Position = Vec3d(10, 0, 0);
    const auto& overlaps = Tick();
    ASSERT_EQ(overlaps.Occurrences().size(), 1u);
    EXPECT_EQ(overlaps.Occurrences()[0].Pair, (SensorPair{ sensor, actor }));
    EXPECT_EQ(overlaps.Occurrences()[0].Transition, SensorTransition::Stay);
}

TEST_F(SensorScheduleTest, AReusedActivatorIndexExitsTheOldPairAndEntersTheNew)
{
    Spawn(true);
    const auto first = Spawn(false);
    ASSERT_EQ(Tick().Pairs().size(), 1u);
    Entities.DestroyEntity(first);
    const auto second = Spawn(false);
    ASSERT_EQ(first.Index, second.Index);
    ASSERT_NE(first.Generation, second.Generation);
    const auto& overlaps = Tick();
    ASSERT_EQ(overlaps.Occurrences().size(), 2u);
    for (const SensorOccurrence& occurrence : overlaps.Occurrences())
        EXPECT_EQ(occurrence.Transition,
                  occurrence.Pair.Activator == second ? SensorTransition::Enter : SensorTransition::Exit);
}

TEST_F(SensorScheduleTest, CharacterSnapAndReconciliationSkipCorrectedSpace)
{
    const auto sensor = Spawn(true);
    Entities.TryGet<LocalTransform>(sensor)->Value.Position = Vec3d::Zero();
    const auto actor = Spawn(false);
    Entities.TryGet<LocalTransform>(actor)->Value.Position = Vec3d(-5, 0, 0);
    EXPECT_TRUE(Tick().Pairs().empty());
    auto& movers = Schedule.Get<PhysicsStepSystem>()->GetCharacterMovers();
    ASSERT_TRUE(movers.SetPosition(Entities, actor, Vec3d(5, 0, 0)));
    EXPECT_TRUE(Tick().Occurrences().empty());
    ASSERT_TRUE(movers.RestorePosition(Entities, actor, Vec3d(-5, 0, 0)));
    EXPECT_TRUE(Tick().Occurrences().empty());
    ASSERT_TRUE(movers.RestorePosition(Entities, actor, Vec3d::Zero()));
    const auto& arrival = Tick();
    ASSERT_EQ(arrival.Occurrences().size(), 1u);
    EXPECT_EQ(arrival.Occurrences()[0].Transition, SensorTransition::Enter);
    ASSERT_TRUE(movers.SetPosition(Entities, actor, Vec3d(5, 0, 0)));
    const auto& departure = Tick();
    ASSERT_EQ(departure.Occurrences().size(), 1u);
    EXPECT_EQ(departure.Occurrences()[0].Transition, SensorTransition::Exit);
}

TEST(SensorPhysics, BackendOverflowPreservesLastCompleteOccupancy)
{
    PhysicsWorld world;
    ASSERT_TRUE(AddSensor(world).IsValid());
    ASSERT_TRUE(AddActor(world, Vec3d::Zero(), BodyMotion::Kinematic).IsValid());
    BodyDesc desc;
    desc.Position = Vec3d(5, 0, 0);
    desc.Motion = BodyMotion::Kinematic;
    desc.UserData = PackEntity({ 30, 4 });
    const auto second = world.AddBody(desc);
    SensorOverlaps overlaps(1);
    Sample(world, overlaps, 0);
    ExpectTransitions(overlaps, { SensorTransition::Enter });
    world.SetBodyTransform(second, Vec3d::Zero(), Quatf::Identity());
    overlaps.Begin();
    world.ObserveSensors(overlaps);
    EXPECT_FALSE(overlaps.Commit(1));
    EXPECT_EQ(overlaps.OverflowCount(), 1u);
    EXPECT_TRUE(overlaps.Occurrences().empty());
    ASSERT_EQ(overlaps.Pairs().size(), 1u);
    EXPECT_EQ(overlaps.Pairs()[0], kPair);
}

TEST(SensorPhysics, AddingASensorDoesNotSweepMovementFromAnEarlierSample)
{
    PhysicsWorld world;
    const auto actor = AddActor(world, Vec3d(-5, 0, 0), BodyMotion::Kinematic);
    world.SetBodyTransform(actor, Vec3d(5, 0, 0), Quatf::Identity());
    SensorOverlaps overlaps;
    Sample(world, overlaps, 0);
    ASSERT_TRUE(AddSensor(world).IsValid());
    Sample(world, overlaps, 1);
    EXPECT_TRUE(overlaps.Occurrences().empty());
}

TEST_F(SensorScheduleTest, ParentedKinematicSensorKeepsWorldPose)
{
    Entities.RegisterComponent<WorldTransform>();
    Entities.RegisterComponent<Parent>();
    const auto parent = Entities.CreateEntity();
    Entities.AddComponent<LocalTransform>(parent, LocalTransform{});
    Entities.AddComponent<WorldTransform>(parent, WorldTransform{});
    const auto sensor = Spawn(true);
    Entities.AddComponent<WorldTransform>(sensor, WorldTransform{});
    Entities.AddComponent<Parent>(sensor, Parent{ parent });
    Entities.AddComponent<RigidBody>(sensor, RigidBody{ .Motion = BodyMotion::Kinematic });
    (void)Spawn(false);
    ASSERT_EQ(Tick().Pairs().size(), 1u);
    Entities.TryGet<LocalTransform>(parent)->Value.Position = Vec3d(10, 0, 0);
    const auto& departure = Tick();
    ASSERT_EQ(departure.Occurrences().size(), 1u);
    EXPECT_EQ(departure.Occurrences()[0].Transition, SensorTransition::Exit);
}

TEST(SensorPhysics, BodyTeleportSkipsSpaceAndTransitionsAtDestination)
{
    for (const auto motion : { BodyMotion::Dynamic, BodyMotion::Kinematic })
    {
        PhysicsWorld world;
        ASSERT_TRUE(AddSensor(world).IsValid());
        const auto actor = AddActor(world, Vec3d(-5, 0, 0), motion);
        SensorOverlaps overlaps;
        Sample(world, overlaps, 0);
        world.TeleportBody(actor, Vec3d(5, 0, 0), Quatf::Identity());
        Sample(world, overlaps, 1);
        EXPECT_TRUE(overlaps.Occurrences().empty());
        world.TeleportBody(actor, Vec3d::Zero(), Quatf::Identity());
        Sample(world, overlaps, 2);
        ExpectTransitions(overlaps, { SensorTransition::Enter });
        world.TeleportBody(actor, Vec3d(-5, 0, 0), Quatf::Identity());
        Sample(world, overlaps, 3);
        ExpectTransitions(overlaps, { SensorTransition::Exit });
        world.SetBodyTransform(actor, Vec3d(5, 0, 0), Quatf::Identity());
        Sample(world, overlaps, 4);
        ExpectTransitions(overlaps, { SensorTransition::Enter, SensorTransition::Exit });
    }
}

TEST(SensorPhysics, MovementAfterTeleportStillSweepsFromTheRelocatedPose)
{
    PhysicsWorld world;
    ASSERT_TRUE(AddSensor(world).IsValid());
    const auto actor = AddActor(world, Vec3d(5, 0, 0));
    SensorOverlaps overlaps;
    Sample(world, overlaps, 0);
    world.SetLinearVelocity(actor, Vec3d(100, 0, 0));
    world.TeleportBody(actor, Vec3d(-5, 0, 0), Quatf::Identity());
    EXPECT_EQ(world.GetLinearVelocity(actor), Vec3d(100, 0, 0));
    world.Step(0.1f);
    Sample(world, overlaps, 1);
    ExpectTransitions(overlaps, { SensorTransition::Enter, SensorTransition::Exit });
}

TEST(SensorPhysics, DrivenPoseMovementAfterTeleportStillSweeps)
{
    PhysicsWorld world;
    ASSERT_TRUE(AddSensor(world).IsValid());
    const auto actor = AddActor(world, Vec3d(5, 0, 0));
    DrivenPoseConstraintDesc desc;
    desc.Follower = actor;
    const auto constraint = world.AddDrivenPoseConstraint(desc);
    DrivenPoseTarget target;
    target.WorldFrame = { Vec3d(-5, 0, 0), Quatf::Identity() };
    target.Teleported = true;
    target.LinearVelocity = Vec3d(100, 0, 0);
    world.SetDrivenPoseTarget(constraint, target);
    world.Step(0.1f);
    SensorOverlaps overlaps;
    Sample(world, overlaps, 1);
    ExpectTransitions(overlaps, { SensorTransition::Enter, SensorTransition::Exit });
}

TEST_F(SensorScheduleTest, KinematicAuthoredMovementKeepsFastCrossings)
{
    const auto sensor = Spawn(true);
    const auto actor = Entities.CreateEntity();
    LocalTransform transform;
    transform.Value.Position = Vec3d(-5, 0, 0);
    Entities.AddComponent<LocalTransform>(actor, transform);
    Entities.AddComponent<Collider>(actor, Collider{});
    Entities.AddComponent<RigidBody>(actor, RigidBody{ .Motion = BodyMotion::Kinematic });
    EXPECT_TRUE(Tick().Occurrences().empty());
    Entities.TryGet<LocalTransform>(actor)->Value.Position = Vec3d(5, 0, 0);
    const auto& crossing = Tick();
    ASSERT_EQ(crossing.Occurrences().size(), 2u);
    EXPECT_EQ(crossing.Occurrences()[0].Pair, (SensorPair{ sensor, actor }));
    EXPECT_EQ(crossing.Occurrences()[0].Transition, SensorTransition::Enter);
    EXPECT_EQ(crossing.Occurrences()[1].Transition, SensorTransition::Exit);
}

TEST(SensorPhysics, EmptySensorSceneSkipsQueriesButAdvancesBodyAndCharacterHistory)
{
    PhysicsWorld world;
    const auto actor = AddActor(world, Vec3d(-5, 0, 0), BodyMotion::Kinematic);
    CharacterMover mover(world, CharacterMoverConfig{}, Vec3d(-5, 0, 1.5f));
    CharacterMoveRequest move(Gravity{}.Acceleration(), Vec3d::Up());
    move.DeltaSeconds = 0.1f;
    move.Velocity = Vec3d(100, 0, 0);
    (void)mover.Move(move);
    world.SetBodyTransform(actor, Vec3d(5, 0, 0), Quatf::Identity());
    SensorOverlaps overlaps;
    overlaps.Begin();
    world.ObserveSensors(overlaps);
    mover.ObserveSensors({ 30, 4 }, overlaps);
    ASSERT_TRUE(overlaps.Commit(0));
    EXPECT_EQ(overlaps.QueryCounts().Overlaps, 0u);
    EXPECT_EQ(overlaps.QueryCounts().Casts, 0u);
    const auto sensor = AddSensor(world);
    ASSERT_TRUE(sensor.IsValid());
    EXPECT_EQ(world.SensorCount(), 1u);
    overlaps.Begin();
    world.ObserveSensors(overlaps);
    mover.ObserveSensors({ 30, 4 }, overlaps);
    ASSERT_TRUE(overlaps.Commit(1));
    EXPECT_EQ(overlaps.QueryCounts().Overlaps, 2u);
    EXPECT_EQ(overlaps.QueryCounts().Casts, 0u);
    EXPECT_TRUE(overlaps.Occurrences().empty());
    world.RemoveBody(sensor);
    EXPECT_EQ(world.SensorCount(), 0u);
    Sample(world, overlaps, 2);
    EXPECT_EQ(overlaps.QueryCounts().Overlaps, 0u);
}

TEST(SensorPhysics, SleepingBodyStillObservesRelocatedSensor)
{
    PhysicsWorld world;
    const auto sensor = AddSensor(world, Vec3d(5, 0, 0));
    const auto actor = AddActor(world, Vec3d::Zero());
    for (int i = 0; i < 120; ++i)
        world.Step(1.0f / 60);
    ASSERT_FALSE(world.IsBodyActive(actor));
    SensorOverlaps overlaps;
    Sample(world, overlaps, 0);
    EXPECT_TRUE(overlaps.Occurrences().empty());
    world.SetBodyTransform(sensor, Vec3d::Zero(), Quatf::Identity());
    Sample(world, overlaps, 1);
    ExpectTransitions(overlaps, { SensorTransition::Enter });
    world.SetBodyTransform(sensor, Vec3d(5, 0, 0), Quatf::Identity());
    Sample(world, overlaps, 2);
    ExpectTransitions(overlaps, { SensorTransition::Exit });
}

TEST(SensorSeeding, ASeededPairFoundOccupiedIsEstablishedWithoutAnEnter)
{
    SensorOverlaps overlaps;
    const SensorPair seeded{ EntityId{ 1, 1 }, EntityId{ 2, 1 } };
    const SensorPair fresh{ EntityId{ 1, 1 }, EntityId{ 3, 1 } };
    overlaps.Seed(seeded);
    overlaps.Begin();
    overlaps.ResumeIf([](SensorPair) { return true; });
    ASSERT_TRUE(overlaps.Observe(seeded, true));
    ASSERT_TRUE(overlaps.Observe(fresh, true));
    ASSERT_TRUE(overlaps.Commit(1));
    ASSERT_EQ(overlaps.Occurrences().size(), 2u);
    EXPECT_EQ(overlaps.Occurrences()[0].Pair, seeded);
    EXPECT_EQ(overlaps.Occurrences()[0].Transition, SensorTransition::Stay);
    EXPECT_EQ(overlaps.Occurrences()[1].Transition, SensorTransition::Enter);
    EXPECT_TRUE(overlaps.Seeds().empty());
    EXPECT_EQ(overlaps.Pairs().size(), 2u);

    overlaps.Begin();
    ASSERT_TRUE(overlaps.Commit(2));
    ASSERT_EQ(overlaps.Occurrences().size(), 2u);
    EXPECT_EQ(overlaps.Occurrences()[0].Transition, SensorTransition::Exit) << "an established seed did not exit";
}

TEST(SensorSeeding, ASeedWaitsForASampleThatDoesNotOverflow)
{
    SensorOverlaps overlaps(1);
    const SensorPair seeded{ EntityId{ 1, 1 }, EntityId{ 2, 1 } };
    overlaps.Seed(seeded);
    overlaps.Begin();
    ASSERT_TRUE(overlaps.Observe({ EntityId{ 3, 1 }, EntityId{ 4, 1 } }, true));
    ASSERT_FALSE(overlaps.Observe({ EntityId{ 5, 1 }, EntityId{ 6, 1 } }, true));
    overlaps.ResumeIf([](SensorPair) { return true; });
    ASSERT_FALSE(overlaps.Commit(1));
    EXPECT_EQ(overlaps.Seeds().size(), 1u) << "a sample that tells nothing took the seed";
    overlaps.Begin();
    overlaps.ResumeIf([](SensorPair) { return true; });
    ASSERT_TRUE(overlaps.Commit(2));
    ASSERT_EQ(overlaps.Occurrences().size(), 1u);
    EXPECT_EQ(overlaps.Occurrences()[0].Pair, seeded);
    EXPECT_EQ(overlaps.Occurrences()[0].Transition, SensorTransition::Exit);
}

TEST(SensorSeeding, PairsSuspendedPastTheCapacityAreRefusedAndCounted)
{
    SensorOverlaps overlaps(1);
    const SensorPair first{ EntityId{ 1, 1 }, EntityId{ 2, 1 } };
    const SensorPair second{ EntityId{ 3, 1 }, EntityId{ 4, 1 } };
    const auto sampleThenSuspend = [&](SensorPair pair, std::uint64_t tick) {
        for (const std::uint64_t sample : { tick, tick + 1 })
        {
            overlaps.Begin();
            ASSERT_TRUE(overlaps.Observe(pair, true));
            ASSERT_TRUE(overlaps.Commit(sample));
        }
        overlaps.SuspendIf([&](SensorPair held) { return held == pair; });
        EXPECT_TRUE(overlaps.Pairs().empty());
    };
    sampleThenSuspend(first, 1);
    EXPECT_EQ(overlaps.RefusedSeedCount(), 0u);
    sampleThenSuspend(second, 3);
    ASSERT_EQ(overlaps.Seeds().size(), 1u);
    EXPECT_EQ(overlaps.Seeds()[0], first);
    EXPECT_EQ(overlaps.RefusedSeedCount(), 1u);
}

TEST(SensorSeeding, SeedsPastTheCapacityAreRefusedAndCounted)
{
    SensorOverlaps overlaps(2);
    const std::vector<SensorSeed> seeds{ { PersistentEntityId{ 1 }, PersistentEntityId{ 2 } },
                                         { PersistentEntityId{ 1 }, PersistentEntityId{ 3 } },
                                         { PersistentEntityId{ 1 }, PersistentEntityId{ 4 } } };
    overlaps.Await(seeds);
    EXPECT_EQ(overlaps.Awaited().size(), 2u);
    EXPECT_EQ(overlaps.RefusedSeedCount(), 1u);
    overlaps.Await(std::span(seeds).first(1));
    EXPECT_EQ(overlaps.Awaited().size(), 2u) << "a seed already awaited was added twice";
    EXPECT_EQ(overlaps.RefusedSeedCount(), 1u);
}
