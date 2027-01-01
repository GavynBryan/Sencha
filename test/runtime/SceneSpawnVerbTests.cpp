// scene.spawn, which stays with the zone it is made in, and scene.spawn_hold, which is there while held.

#include "../support/TurnedUps.h"
#include "GainingZone.h"

#include <app/GameContexts.h>
#include <authored/AuthoredApi.h>
#include <authored/AuthoredEventDispatcher.h>
#include <authored/AuthoredEventRegistry.h>
#include <core/config/EngineConfig.h>
#include <ecs/StoragePartitionSet.h>
#include <net/NetReplicationComponents.h>
#include <net/NetSpawnPrefab.h>
#include <physics/PhysicsStepSystem.h>
#include <physics/components/Collider.h>
#include <physics/components/RigidBody.h>
#include <projectile/Projectile.h>
#include <runtime/RuntimeFrameLoop.h>
#include <runtime/spawn/HeldSceneSpawns.h>
#include <runtime/spawn/SceneSpawnEvents.h>
#include <runtime/spawn/SceneSpawnVerbs.h>
#include <world/serialization/EntityPatch.h>
#include <zone/GainedSpawnRequests.h>
#include <zone/KeptWithZone.h>

#include <gtest/gtest.h>

#include <memory>
#include <optional>
#include <vector>

namespace
{
constexpr PersistentEntityId kAltar{ 0x20 };
constexpr AssetId kGuard{ 0x6A4D000000000001ull };
constexpr AssetId kPatrol{ 0x9A7401000000001ull };
constexpr AssetId kNotCooked{ 0xDEAD000000000001ull };

constexpr AssetId kGrenade{ 0x6E4ADE000000001ull };
constexpr AssetId kBolt{ 0xB017000000000001ull };
const AssetRef kGrenadeScene{ .Type = AssetType::Scene, .Id = kGrenade };
const AssetRef kBoltScene{ .Type = AssetType::Scene, .Id = kBolt };
const AssetRef kGuardScene{ .Type = AssetType::Scene, .Id = kGuard };
const AssetRef kPatrolScene{ .Type = AssetType::Scene, .Id = kPatrol };

SmapEntityRecord At(Vec3d place, std::optional<std::uint32_t> parent = std::nullopt)
{
    SmapEntityRecord record;
    record.Parent = parent.value_or(record.Parent);
    record.Components.emplace_back(MakeComponentTypeId("Transform"), GainingZone::Placed(place));
    return record;
}

struct SpawnEnd
{
    EntityId At;
    EntityId Root;
};

struct SpawnEndsHeard
{
    void Take(AuthoredAnnouncement& announcement, AuthoredEventReceipt&)
    {
        const HeldOccurrence held = announcement.Hold();
        SpawnEnd end{ .At = held->At.Source, .Root = {} };
        if (held->At.Event == Spawned)
        {
            EXPECT_TRUE(held->Payload.TryGetEntity(0, end.Root));
        }
        Ends.push_back(end);
    }

    AuthoredEventId Spawned;
    std::vector<SpawnEnd> Ends;
};

struct SpawningZone
{
    SpawningZone()
    {
        AuthoredEventRegistrationScope declared(Vocabulary, "engine");
        DeclareAuthoredEvent<SceneSpawned>(declared);
        DeclareAuthoredEvent<SceneSpawnFailed>(declared);
        EXPECT_TRUE(declared.Commit());
        Heard.Spawned = Vocabulary.Find(kAuthoredEventName<SceneSpawned>);
        Hearing = Events.Receive<&SpawnEndsHeard::Take>(Heard);

        SmapContents guard;
        guard.Entities = { At(Vec3d{ 0.0, 1.0, 0.0 }), At(Vec3d{ 0.0, 0.5, 0.0 }, 0) };
        (void)Zone.Publish(guard, "guard", kGuard);
        SmapContents patrol;
        patrol.Entities = { At(Vec3d{ -1.0, 0.0, 0.0 }), At(Vec3d{ 1.0, 0.0, 0.0 }), At(Vec3d{ 0.0, 2.0, 0.0 }, 1) };
        (void)Zone.Publish(patrol, "patrol", kPatrol);
        PublishPrefab("grenade", kGrenade, Collider{ CollisionShape::MakeSphere(0.1f) },
                      RigidBody{ .Motion = BodyMotion::Dynamic, .LinearDamping = 0.0f });
        PublishPrefab("bolt", kBolt, Projectile{});

        Zone.WhileChanging = [this](std::span<const ZoneResidencyChange> changes) {
            ZoneResidencyContext context{ Config, Zone.Entities(), changes };
            Held.ZoneResidency(context);
        };
    }

    // One entity a metre above where the scene is placed.
    template <typename... Components>
    void PublishPrefab(std::string_view name, AssetId id, const Components&... components)
    {
        const EntityId model = Zone.Entities().CreateEntity();
        (Zone.Entities().AddComponent<Components>(model, components), ...);
        PublishAsWritten(name, id, model);
    }
    void PublishAsWritten(std::string_view name, AssetId id, EntityId model)
    {
        const JsonValue written = WriteEntityRecord(Zone.Entities(), model, Zone.Serializers, Zone.Context,
                                                    { .Declared = { .Authored = true, .Saved = true } },
                                                    SceneRecordPurpose::Save);
        Zone.Entities().DestroyEntity(model);
        SmapContents scene;
        scene.Entities = { At(Vec3d{ 0.0, 1.0, 0.0 }) };
        for (const auto& [key, record] : written.AsObject())
            scene.Entities[0].Components.emplace_back(Zone.Serializers.FindByJsonKey(key)->TypeId(), record);
        (void)Zone.Publish(scene, name, id);
    }

    void Import()
    {
        Zone.Import();
        const Transform3f place(Vec3d{ 4.0, 0.0, 5.0 }, Quatf::FromPitchYawRollDegrees(Vec3d(0.0f, 90.0f, 0.0f)),
                                Vec3d{ 3.0, 3.0, 3.0 });
        World& world = Zone.Entities();
        world.TryGet<LocalTransform>(Altar())->Value = place;
        ASSERT_NE(world.TryGet<WorldTransform>(Altar()), nullptr);
        world.TryGet<WorldTransform>(Altar())->Value = place;
    }

    EntityId Altar() { return Zone.Resolve(kAltar); }

    void Tick()
    {
        StoragePartitionSet partitions;
        FixedLogicContext fixed{ .Config = Config,
                                 .Runtime = Frames,
                                 .Time = FixedSimTime{ .DeltaSeconds = 0.1, .TickIndex = ++TickIndex },
                                 .Entities = Zone.Entities(),
                                 .Partitions = partitions };
        Held.FixedLogic(fixed);
    }

    void DrainAndTick()
    {
        Zone.Drain();
        Tick();
    }

    VerbInvocation Holder(std::uint64_t key = 1)
    {
        VerbInvocation invocation;
        invocation.Owner = LeaseOwner{ Altar(), key };
        return invocation;
    }

    LeaseStanding Standing(std::uint64_t key = 1) { return Verbs.HoldStanding(Holder(key).Owner); }

    std::vector<EntityId> Roots()
    {
        std::vector<EntityId> roots;
        World& world = Zone.Entities();
        world.ForEachComponent<SceneInstance>([&](EntityId entity, const SceneInstance&) {
            if (world.TryGet<Parent>(entity) == nullptr)
                roots.push_back(entity);
        });
        return roots;
    }

    LoggingProvider Logging;
    AuthoredEventRegistry Vocabulary;
    AuthoredEventDispatcher Events{ Vocabulary, Logging.GetLogger<SpawningZone>() };
    SpawnEndsHeard Heard;
    AuthoredEventReceiverToken Hearing;
    GainingZone Zone{ { kAltar }, &Events };
    HeldSceneSpawns Held{ Zone.Spawns };
    SceneSpawnOperations Verbs{ Zone.Runtime, Zone.Spawns, Held };
    EngineConfig Config;
    RuntimeFrameLoop Frames;
    std::uint64_t TickIndex = 0;
};

const Vec3d kGuardStands{ 4.0, 1.0, 5.0 };
} // namespace

TEST(SceneSpawn, ASpawnedSceneStandsAtTheEntityAsItWasBuiltAndWhoeverAskedIsToldItsRoot)
{
    SpawningZone level;
    level.Import();
    ASSERT_TRUE(level.Verbs.Spawn(kGuardScene, level.Altar()).Answer().Accepted());
    EXPECT_TRUE(level.Heard.Ends.empty());
    level.Zone.Drain();

    ASSERT_EQ(level.Heard.Ends.size(), 1u);
    EXPECT_EQ(level.Heard.Ends[0].At, level.Altar());
    const EntityId guard = level.Heard.Ends[0].Root;
    World& world = level.Zone.Entities();
    ASSERT_TRUE(world.IsAlive(guard));
    EXPECT_TRUE(level.Zone.ChildOf(guard).IsValid());
    EXPECT_EQ(world.GetEntityPartition(guard), level.Zone.Partition());
    const Transform3f stands = world.TryGet<LocalTransform>(guard)->Value;
    EXPECT_NEAR((stands.Position - kGuardStands).Magnitude(), 0.0, 1e-4) << "its own offset in the scene is kept";
    EXPECT_NEAR((stands.Rotation.RotateVector(Vec3d(1.0f, 0.0f, 0.0f))
                 - world.TryGet<WorldTransform>(level.Altar())->Value.Rotation.RotateVector(Vec3d(1.0f, 0.0f, 0.0f)))
                    .Magnitude(),
                0.0, 1e-4);
    EXPECT_EQ(stands.Scale, Vec3d::One()) << "how big the entity is does not size what it spawns";
}

TEST(SceneSpawn, ASpawnedSceneIsBuiltOnEveryMachineAndReturnsReplicatedWithItsZone)
{
    SpawningZone level;
    level.Import();
    ASSERT_TRUE(level.Verbs.Spawn(kGuardScene, level.Altar()).Answer().Accepted());
    level.Zone.Drain();
    ASSERT_EQ(level.Heard.Ends.size(), 1u);
    const auto expectReplicated = [&](EntityId root) {
        const NetSpawnPrefab* prefab = level.Zone.Entities().TryGet<NetSpawnPrefab>(root);
        ASSERT_NE(prefab, nullptr);
        EXPECT_EQ(prefab->Scene, kGuard);
        EXPECT_TRUE(level.Zone.Entities().HasComponent<NetReplicated>(root));
    };
    const EntityId guard = level.Heard.Ends[0].Root;
    expectReplicated(guard);
    const PersistentEntityId id = level.Zone.IdOf(guard);
    const Vec3d walkedTo{ 7.0, 0.0, 7.0 };
    level.Zone.Entities().TryGet<LocalTransform>(guard)->Value.Position = walkedTo;

    level.Zone.Detach();
    level.Import();
    level.Zone.Drain();
    const EntityId back = level.Zone.Resolve(id);
    ASSERT_TRUE(back.IsValid());
    expectReplicated(back);
    EXPECT_EQ(level.Zone.Entities().TryGet<LocalTransform>(back)->Value.Position, walkedTo);
    EXPECT_EQ(level.Heard.Ends.size(), 1u) << "it was spawned once";
}

TEST(SceneSpawn, AZoneUnloadedWhileItsSceneIsStillComingBringsItAndTellsWhoeverAskedWhenItReturns)
{
    SpawningZone level;
    level.Import();
    ASSERT_TRUE(level.Verbs.Spawn(kGuardScene, level.Altar()).Answer().Accepted());
    level.Zone.Gained.Request();
    level.Zone.Detach();
    level.Zone.Drain();
    EXPECT_TRUE(level.Heard.Ends.empty());
    EXPECT_TRUE(level.Roots().empty());

    SpawningZone loaded;
    loaded.Zone.Store().Install(level.Zone.Store().ExportDurable());
    loaded.Import();
    loaded.Zone.Drain();
    ASSERT_EQ(loaded.Heard.Ends.size(), 1u);
    EXPECT_EQ(loaded.Heard.Ends[0].At, loaded.Altar());
    const EntityId guard = loaded.Heard.Ends[0].Root;
    ASSERT_TRUE(loaded.Zone.Entities().IsAlive(guard));
    EXPECT_NEAR((loaded.Zone.Entities().TryGet<LocalTransform>(guard)->Value.Position - kGuardStands).Magnitude(), 0.0,
                1e-4);
    EXPECT_TRUE(loaded.Zone.Entities().HasComponent<NetReplicated>(guard));
}

TEST(SceneSpawn, OneThatArrivesWhileItsZoneSleepsIsToldOfOnceTheZoneWakes)
{
    SpawningZone level;
    level.Import();
    ASSERT_TRUE(level.Verbs.Spawn(kGuardScene, level.Altar()).Answer().Accepted());
    level.Zone.Participate({ .Visible = false, .Physics = false, .Logic = false, .Audio = false });
    level.Zone.Drain();
    level.Zone.Drain();
    EXPECT_TRUE(level.Heard.Ends.empty());

    level.Zone.Participate({ .Visible = false, .Physics = false, .Logic = true, .Audio = false });
    level.Zone.Drain();
    level.Zone.Drain();
    ASSERT_EQ(level.Heard.Ends.size(), 1u);
    EXPECT_EQ(level.Heard.Ends[0].At, level.Altar());
    EXPECT_TRUE(level.Zone.Entities().IsAlive(level.Heard.Ends[0].Root));
    EXPECT_EQ(level.Zone.Members().size(), 0u) << "nothing has captured it yet";
    level.Zone.Detach();
    EXPECT_EQ(level.Zone.Members().size(), 1u);
}

TEST(SceneSpawn, OneThatArrivesWhileItsZoneSleepsGoesToTheClientsAtOnce)
{
    SpawningZone level;
    level.Import();
    ASSERT_TRUE(level.Verbs.Spawn(kGuardScene, level.Altar()).Answer().Accepted());
    level.Zone.Participate({ .Visible = true, .Physics = false, .Logic = false, .Audio = false });
    level.Zone.Drain();
    EXPECT_TRUE(level.Heard.Ends.empty());
    ASSERT_EQ(level.Roots().size(), 1u);
    EXPECT_TRUE(level.Zone.Entities().HasComponent<NetReplicated>(level.Roots()[0]));
}

TEST(SceneSpawn, OneThatArrivedInAZoneThatSleptAndUnloadedIsMadeOnceWhenItReturns)
{
    SpawningZone level;
    level.Import();
    ASSERT_TRUE(level.Verbs.Spawn(kGuardScene, level.Altar()).Answer().Accepted());
    level.Zone.Participate({ .Visible = false, .Physics = false, .Logic = false, .Audio = false });
    level.Zone.Drain();
    level.Zone.Detach();
    level.Zone.Drain();
    EXPECT_TRUE(level.Heard.Ends.empty());

    level.Import();
    level.Zone.Drain();
    ASSERT_EQ(level.Heard.Ends.size(), 1u);
    EXPECT_TRUE(level.Zone.Entities().IsAlive(level.Heard.Ends[0].Root));
    EXPECT_EQ(level.Roots().size(), 1u);
}

TEST(SceneSpawn, OneStillComingAsTheLevelChangesNeverArrivesAndNobodyIsTold)
{
    SpawningZone level;
    level.Import();
    ASSERT_TRUE(level.Verbs.Spawn(kGuardScene, level.Altar()).Answer().Accepted());
    level.Zone.Gained.Request();
    level.Zone.Entities().GetResource<GainedSpawnRequests>().Clear();
    level.Zone.Drain();
    level.Zone.Drain();
    EXPECT_TRUE(level.Heard.Ends.empty()) << "whoever stands there now did not ask for it";
    EXPECT_TRUE(level.Roots().empty());

    ASSERT_TRUE(level.Verbs.Spawn(kGuardScene, level.Altar()).Answer().Accepted());
    level.Zone.Drain();
    level.Zone.Drain();
    ASSERT_EQ(level.Heard.Ends.size(), 1u) << "one asked for since comes as ever";
    EXPECT_TRUE(level.Heard.Ends[0].Root.IsValid());
}

TEST(SceneSpawn, ASceneThatCannotStayFailsAndLeavesNothingBehind)
{
    SpawningZone level;
    level.Import();
    ASSERT_TRUE(level.Verbs.Spawn(kPatrolScene, level.Altar()).Answer().Accepted());
    level.Zone.Drain();
    level.Zone.Drain();
    ASSERT_EQ(level.Heard.Ends.size(), 1u) << "two entities at its top cannot be kept as one";
    EXPECT_EQ(level.Heard.Ends[0].At, level.Altar());
    EXPECT_FALSE(level.Heard.Ends[0].Root.IsValid());
    EXPECT_TRUE(level.Roots().empty());
}

TEST(SceneSpawn, ASceneNotInTheContentOrAPlaceThatStandsNowhereIsRefused)
{
    SpawningZone level;
    level.Import();
    const AssetRef unknown{ .Type = AssetType::Scene, .Id = kNotCooked };
    EXPECT_EQ(level.Verbs.Spawn(unknown, level.Altar()).Answer().Status, VerbAdmission::UnresolvedReference);
    EXPECT_EQ(level.Verbs.Hold(level.Holder(), unknown, level.Altar()).Answer().Status,
              VerbAdmission::UnresolvedReference);
    const EntityId nowhere = level.Zone.Entities().CreateEntity(level.Zone.Partition());
    EXPECT_EQ(level.Verbs.Spawn(kGuardScene, nowhere).Answer().Detail,
              VerbAnswerOf(SceneSpawnRefusal::NoPlace).Detail);
    const EntityId inNoZone = level.Zone.Entities().CreateEntity();
    level.Zone.Entities().AddComponent<WorldTransform>(inNoZone, WorldTransform{});
    EXPECT_EQ(level.Verbs.Hold(level.Holder(), kGuardScene, inNoZone).Answer().Detail,
              VerbAnswerOf(SceneSpawnRefusal::NoZone).Detail);
    level.Zone.Drain();
    EXPECT_TRUE(level.Heard.Ends.empty());
    EXPECT_TRUE(level.Roots().empty());
}

TEST(SceneSpawnHold, IsHeldWhileItLoadsAndUntilEverythingAtItsTopIsGone)
{
    SpawningZone level;
    level.Import();
    ASSERT_TRUE(level.Verbs.Hold(level.Holder(), kPatrolScene, level.Altar()).Answer().Accepted());
    level.Tick();
    EXPECT_EQ(level.Standing(), LeaseStanding::Held);
    level.Zone.Drain();
    EXPECT_EQ(level.Standing(), LeaseStanding::Held);
    level.Tick();
    const std::vector<EntityId> patrol = level.Roots();
    ASSERT_EQ(patrol.size(), 2u);

    World& world = level.Zone.Entities();
    const EntityId dropped = level.Zone.ChildOf(level.Zone.ChildOf(patrol[0]).IsValid() ? patrol[0] : patrol[1]);
    ASSERT_TRUE(dropped.IsValid());
    world.RemoveComponent<Parent>(dropped);
    world.DestroyEntity(patrol[0]);
    level.Tick();
    EXPECT_EQ(level.Standing(), LeaseStanding::Held) << "one of them is left";
    world.DestroyEntity(patrol[1]);
    level.Tick();
    ASSERT_TRUE(world.IsAlive(dropped));
    EXPECT_EQ(level.Standing(), LeaseStanding::Completed) << "what one of them dropped does not count";
}

TEST(SceneSpawnHold, LettingGoRemovesWhatIsLeftAndOneStillLoadingNeverArrives)
{
    SpawningZone level;
    level.Import();
    ASSERT_TRUE(level.Verbs.Hold(level.Holder(1), kPatrolScene, level.Altar()).Answer().Accepted());
    level.DrainAndTick();
    ASSERT_EQ(level.Roots().size(), 2u);
    (void)level.Verbs.LetGo(level.Holder(1));
    ASSERT_TRUE(level.Verbs.Hold(level.Holder(2), kGuardScene, level.Altar()).Answer().Accepted());
    (void)level.Verbs.LetGo(level.Holder(2));
    level.DrainAndTick();
    level.DrainAndTick();
    EXPECT_TRUE(level.Roots().empty());
}

TEST(SceneSpawnHold, TakenAgainItSpawnsTheSceneAfresh)
{
    SpawningZone level;
    level.Import();
    ASSERT_TRUE(level.Verbs.Hold(level.Holder(), kGuardScene, level.Altar()).Answer().Accepted());
    level.DrainAndTick();
    const std::vector<EntityId> first = level.Roots();
    ASSERT_EQ(first.size(), 1u);
    ASSERT_TRUE(level.Verbs.Hold(level.Holder(), kGuardScene, level.Altar()).Answer().Accepted());
    level.DrainAndTick();
    level.DrainAndTick();
    const std::vector<EntityId> again = level.Roots();
    ASSERT_EQ(again.size(), 1u);
    EXPECT_NE(again[0], first[0]);
    EXPECT_EQ(level.Standing(), LeaseStanding::Held);
}

TEST(SceneSpawnHold, AHeldSceneWithOneEntityAtItsTopIsBuiltOnEveryMachineAndIsNotSaved)
{
    SpawningZone level;
    level.Import();
    ASSERT_TRUE(level.Verbs.Hold(level.Holder(), kGuardScene, level.Altar()).Answer().Accepted());
    level.DrainAndTick();
    const std::vector<EntityId> guard = level.Roots();
    ASSERT_EQ(guard.size(), 1u);
    World& world = level.Zone.Entities();
    ASSERT_NE(world.TryGet<NetSpawnPrefab>(guard[0]), nullptr);
    EXPECT_EQ(world.TryGet<NetSpawnPrefab>(guard[0])->Scene, kGuard);
    EXPECT_TRUE(world.HasComponent<NetReplicated>(guard[0]));
    EXPECT_FALSE(IsKeptWithZone(world, guard[0]));
    level.Zone.Detach();
    EXPECT_TRUE(level.Zone.Members().empty());
}

TEST(SceneSpawnHold, AZoneThatUnloadsWithAnyOfItFailsTheHoldWhetherOrNotItHadArrived)
{
    SpawningZone level;
    level.Import();
    ASSERT_TRUE(level.Verbs.Hold(level.Holder(1), kPatrolScene, level.Altar()).Answer().Accepted());
    level.DrainAndTick();
    ASSERT_TRUE(level.Verbs.Hold(level.Holder(2), kGuardScene, level.Altar()).Answer().Accepted());
    const LeaseOwner arrived = level.Holder(1).Owner;
    const LeaseOwner coming = level.Holder(2).Owner;
    level.Zone.Detach();
    level.DrainAndTick();
    EXPECT_EQ(level.Verbs.HoldStanding(arrived), LeaseStanding::Failed);
    EXPECT_EQ(level.Verbs.HoldStanding(coming), LeaseStanding::Failed);
    EXPECT_TRUE(level.Roots().empty());
}

TEST(SceneSpawnHold, OneThatWalkedToAnotherZoneIsStillHeldWhenTheZoneItCameFromUnloads)
{
    SpawningZone level;
    level.Import();
    ASSERT_TRUE(level.Verbs.Hold(level.Holder(), kGuardScene, level.Altar()).Answer().Accepted());
    const LeaseOwner owner = level.Holder().Owner;
    level.DrainAndTick();
    const std::vector<EntityId> guard = level.Roots();
    ASSERT_EQ(guard.size(), 1u);
    constexpr ZoneId hall{ 0x4A11 };
    (void)level.Zone.Runtime.AttachZone(hall);
    ASSERT_TRUE(level.Zone.Runtime.MoveEntityToZone(guard[0], hall));
    level.Zone.Detach();
    level.Tick();
    ASSERT_TRUE(level.Zone.Entities().IsAlive(guard[0]));
    EXPECT_EQ(level.Verbs.HoldStanding(owner), LeaseStanding::Held);
}

namespace
{
const GravityFrame kOntoTheWall = GravityFrameTurnedBy(TurnedByDegrees(0.0f, 0.0f, 90.0f));

// The altar stands on a wall, with the gravity that goes with it.
void StandOnTheWall(SpawningZone& level)
{
    World& world = level.Zone.Entities();
    world.AddComponent<GravityFrame>(level.Altar(), kOntoTheWall);
    world.TryGet<WorldTransform>(level.Altar())->Value.Rotation = kOntoTheWall.Rotation;
}
} // namespace

TEST(SceneSpawn, WhatOneOnAWallSpawnsStandsAndFallsTheirWayFromItsFirstStep)
{
    for (const AssetRef& scene : { kGrenadeScene, kBoltScene })
    {
        SpawningZone level;
        level.Import();
        StandOnTheWall(level);
        ASSERT_TRUE(level.Verbs.Spawn(scene, level.Altar()).Answer().Accepted());
        level.Zone.Drain();
        ASSERT_EQ(level.Heard.Ends.size(), 1u);
        const EntityId root = level.Heard.Ends[0].Root;
        World& world = level.Zone.Entities();
        ASSERT_TRUE(world.IsAlive(root));
        EXPECT_TRUE(SameFrameBytes(GravityFrameOf(world, root), kOntoTheWall));
        const Vec3d offTheWall = world.TryGet<LocalTransform>(root)->Value.Position - Vec3d{ 4.0, 0.0, 5.0 };
        EXPECT_LT((offTheWall - UpOf(kOntoTheWall)).Magnitude(), 1.0e-5f) << "a metre above it, as in its scene";
        if (scene.Id != kGrenade)
            continue;

        PhysicsStepSystem physics;
        StoragePartitionSet partitions;
        partitions.Add(level.Zone.Partition());
        PhysicsContext context{ level.Config, level.Frames, { 1.0 / 60.0, 1 }, world, partitions, nullptr };
        physics.Physics(context);
        const Vec3d falls = world.TryGet<RigidBody>(root)->LinearVelocity;
        EXPECT_LT((falls + UpOf(kOntoTheWall) * (9.81f / 60.0f)).Magnitude(), 1.0e-3f);
    }
}

TEST(SceneSpawn, AtAMarkerASceneFallsAsItIsAuthoredAndAtSomeoneOnTheFloorTheWorldsWay)
{
    constexpr AssetId kSpider{ 0x591DE40000000001ull };
    const AssetRef spiderScene{ .Type = AssetType::Scene, .Id = kSpider };
    for (const bool atSomeone : { false, true })
    {
        SpawningZone level;
        level.PublishPrefab("spider", kSpider, kOntoTheWall);
        level.Import();
        if (atSomeone)
            level.Zone.Entities().AddComponent<GravityFrame>(level.Altar(), GravityFrame{});
        ASSERT_TRUE(level.Verbs.Spawn(spiderScene, level.Altar()).Answer().Accepted());
        ASSERT_TRUE(level.Verbs.Hold(level.Holder(), spiderScene, level.Altar()).Answer().Accepted());
        level.DrainAndTick();
        const std::vector<EntityId> spiders = level.Roots();
        ASSERT_EQ(spiders.size(), 2u);
        for (const EntityId root : spiders)
            EXPECT_EQ(UpOf(level.Zone.Entities(), root), atSomeone ? Vec3d::Up() : UpOf(kOntoTheWall));
    }
}

TEST(SceneSpawn, OneStillComingAsItsZoneUnloadsFallsTheSameWayWhenItReturns)
{
    SpawningZone level;
    level.Import();
    StandOnTheWall(level);
    ASSERT_TRUE(level.Verbs.Spawn(kGuardScene, level.Altar()).Answer().Accepted());
    level.Zone.Gained.Request();
    level.Zone.Detach();
    level.Zone.Drain();

    SpawningZone loaded;
    loaded.Zone.Store().Install(level.Zone.Store().ExportDurable());
    loaded.Import();
    loaded.Zone.Drain();
    ASSERT_EQ(loaded.Heard.Ends.size(), 1u);
    EXPECT_TRUE(SameFrameBytes(GravityFrameOf(loaded.Zone.Entities(), loaded.Heard.Ends[0].Root), kOntoTheWall));
}

TEST(SceneSpawnHold, EverythingAtTheTopOfAHeldSceneFallsTheWayOfWhoItIsSpawnedAt)
{
    SpawningZone level;
    level.Import();
    StandOnTheWall(level);
    ASSERT_TRUE(level.Verbs.Hold(level.Holder(), kPatrolScene, level.Altar()).Answer().Accepted());
    level.DrainAndTick();
    const std::vector<EntityId> patrol = level.Roots();
    ASSERT_EQ(patrol.size(), 2u);
    for (const EntityId root : patrol)
        EXPECT_TRUE(SameFrameBytes(GravityFrameOf(level.Zone.Entities(), root), kOntoTheWall));
}
