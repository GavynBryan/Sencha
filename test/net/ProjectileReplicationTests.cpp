// A projectile launched on the authority reaches a client as the prefab it was
// built from, carrying who launched it as the client knows that entity and the
// ticks it flew between, and goes when the authority lets it go. The client
// never receives, and never runs, the authority's working state.

#include <gtest/gtest.h>

#include "StubPrefabSpawner.h"
#include "../support/LinkedZonesFixture.h"

#include <core/config/EngineConfig.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <ecs/WorldComponentSchema.h>
#include <net/NetReplicationComponents.h>
#include <net/NetSpawnPrefab.h>
#include <net/ReplicationChangeStore.h>
#include <net/ReplicationInterpolation.h>
#include <net/ReplicationSnapshot.h>
#include <physics/PhysicsWorld.h>
#include <projectile/Projectile.h>
#include <projectile/ProjectileState.h>
#include <projectile/ProjectileSystem.h>
#include <render/StaticMeshComponent.h>
#include <runtime/RuntimeFrameLoop.h>
#include <world/ComponentRegistrar.h>
#include <world/RuntimeComponentSchema.h>
#include <world/relocation/RelocationSerial.h>
#include <world/transform/TransformComponents.h>
#include <zone/ResolvedLinks.h>
#include <zone_rules/EngineZoneRules.h>
#include <zone/ZonePackageImporter.h>

#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace
{
constexpr std::size_t kSnapshotBytes = 64 * 1024;
const AssetId kBolt{ 0xB017 };

std::vector<EntityId> BuildBolt(World& world, StoragePartitionId partition)
{
    Projectile projectile;
    projectile.Speed = 10.0f;
    projectile.Lifetime = 0.3f;
    const EntityId root = world.CreateEntity(partition);
    world.AddComponent<LocalTransform>(root, LocalTransform{});
    world.AddComponent<WorldTransform>(root, WorldTransform{});
    world.AddComponent<StaticMeshComponent>(root, StaticMeshComponent{});
    world.AddComponent<Projectile>(root, projectile);
    return { root };
}

struct SealedTables
{
    SealedTables()
    {
        ComponentRegistrar components(&Schema, nullptr, &Layout);
        RegisterEngineComponents(components);
        Schema.Seal();
        Layout.Seal();
    }

    WorldComponentSchema Schema;
    ReplicationLayout Layout;
};

// Two worlds from one sealed schema, with a snapshot carried between them as
// bytes; see ReplicationSnapshotTests for the harness this is the shape of. The
// authority is a runtime world, with zones and links, when asked for one.
struct Pair
{
    explicit Pair(bool runtime = false)
        : Runtime(runtime ? std::make_unique<RuntimeWorld>(Tables.Schema) : nullptr)
        , Authority(Runtime != nullptr ? Runtime->Entities() : Plain)
    {
        if (Runtime == nullptr)
            Schema.Apply(Plain);
        Schema.Apply(Client);
    }

    SealedTables Tables;
    WorldComponentSchema& Schema = Tables.Schema;
    ReplicationLayout& Layout = Tables.Layout;
    std::unique_ptr<RuntimeWorld> Runtime;
    World Plain;
    World& Authority;
    World Client;
    ReplicationAuthorityIdentity Identity;
    ReplicationChangeStore Changes;
    std::uint64_t Generation = 0;
    ReplicationPeerState Peer;
    ReplicationClientIdentity ClientIdentity;
    NetSnapshotAck ClientAck;
    std::vector<std::byte> Scratch = std::vector<std::byte>(kSnapshotBytes);

    void Replicate(std::uint64_t tick, INetPrefabSpawner& prefabs, ReplicationInterpolation& interpolation)
    {
        Changes.Update(Authority, Layout, Identity, ++Generation);
        SnapshotWriteRequest write;
        write.Changes = &Changes;
        write.Layout = &Layout;
        write.Peer = &Peer;
        write.Tick = tick;
        write.Sequence = Peer.NextSnapshotSequence();
        const SnapshotWriteResult written = ReplicationWriteSnapshot(write, std::span(Scratch));
        ASSERT_TRUE(written.Ok);

        SnapshotApplyRequest apply;
        apply.Target = &Client;
        apply.Schema = &Schema;
        apply.Layout = &Layout;
        apply.Identity = &ClientIdentity;
        apply.Prefabs = &prefabs;
        apply.Interpolation = &interpolation;
        const SnapshotApplyResult applied =
            ReplicationApplySnapshot(apply, std::span(Scratch).subspan(0, written.BytesWritten));
        ASSERT_TRUE(applied.Ok()) << SnapshotApplyErrorToString(applied.Error);
        if (applied.Complete())
        {
            ClientAck.Observe(applied.Sequence);
            Peer.Acknowledge(ClientAck);
        }
    }

    [[nodiscard]] EntityId Mirror(EntityId authorityEntity) const
    {
        const NetEntityId id = Identity.TryFind(authorityEntity);
        return id.IsValid() ? ClientIdentity.TryResolve(id) : EntityId{};
    }
};
} // namespace

TEST(ProjectileReplication, AClientBuildsTheProjectilesPrefabAndKnowsWhoLaunchedItAndWhenItFlew)
{
    Pair pair;
    StubPrefabSpawner authorityPrefabs;
    StubPrefabSpawner clientPrefabs;
    authorityPrefabs.Register(kBolt, BuildBolt);
    clientPrefabs.Register(kBolt, BuildBolt);
    ReplicationInterpolation interpolation;
    PhysicsWorld physics;
    ProjectileSystem system(pair.Authority,
                            ProjectileSystem::Services{ .Physics = &physics, .Prefabs = &authorityPrefabs });
    system.SetLingerTicks(2);

    const EntityId shooter = pair.Authority.CreateEntity();
    pair.Authority.AddComponent<NetReplicated>(shooter);
    pair.Authority.AddComponent<LocalTransform>(shooter, LocalTransform{});

    EngineConfig config;
    RuntimeFrameLoop runtime;
    StoragePartitionSet logic;
    logic.Add(StoragePartitionId::Default());
    auto tick = [&](std::uint64_t index) {
        FixedLogicContext fixed{ .Config = config,
                                 .Runtime = runtime,
                                 .Time = FixedSimTime{ .DeltaSeconds = 0.1, .TickIndex = index },
                                 .Entities = pair.Authority,
                                 .Partitions = logic };
        system.FixedLogic(fixed);
    };

    const EntityId bolt = system.Launch(ProjectileLaunch{ .Prefab = kBolt,
                                                          .Instigator = shooter,
                                                          .Direction = Vec3d(1.0f, 0.0f, 0.0f),
                                                          .Tick = 1 });
    ASSERT_TRUE(bolt.IsValid());
    tick(1);
    pair.Replicate(1, clientPrefabs, interpolation);

    const EntityId mirror = pair.Mirror(bolt);
    ASSERT_TRUE(mirror.IsValid());
    EXPECT_TRUE(pair.Client.HasComponent<Projectile>(mirror)) << "built from the prefab the authority named";
    EXPECT_TRUE(pair.Client.HasComponent<StaticMeshComponent>(mirror)) << "with the body the prefab gives it";
    const ProjectileFlight* flight = pair.Client.TryGet<ProjectileFlight>(mirror);
    ASSERT_NE(flight, nullptr);
    EXPECT_EQ(flight->Instigator, pair.Mirror(shooter)) << "its instigator, as this machine knows that entity";
    EXPECT_EQ(flight->LaunchTick, 1u);
    EXPECT_EQ(flight->EndTick, 0u);
    EXPECT_FALSE(pair.Client.HasComponent<ProjectileMotion>(mirror)) << "the authority's working state stays there";

    tick(2);
    tick(3);
    pair.Replicate(3, clientPrefabs, interpolation);
    EXPECT_EQ(pair.Client.TryGet<ProjectileFlight>(mirror)->EndTick, 3u) << "its end reaches the client";

    tick(4);
    tick(5);
    pair.Replicate(5, clientPrefabs, interpolation);
    EXPECT_FALSE(pair.Authority.IsAlive(bolt));
    EXPECT_FALSE(pair.Client.IsAlive(mirror)) << "and it goes when the authority lets it go";
}

TEST(ProjectileReplication, AMirroredProjectileCrossingALinkIsHeldAcrossItsSerialChangeAndNeverDrawnBetween)
{
    using namespace linked_zones;
    constexpr ZoneId kRoom{ 0x81 };
    constexpr ZoneId kHall{ 0x82 };
    constexpr PersistentEntityId kRoomAperture{ 0x10 };
    constexpr PersistentEntityId kHallAperture{ 0x20 };
    Pair pair(true);
    RuntimeWorld& runtime = *pair.Runtime;
    const auto import = [&](ZoneId zone, const EntityBuildPackage& package) {
        ZoneImportError error;
        ASSERT_TRUE(ImportZonePackage(runtime, pair.Schema, zone, package, kPlayed, &error)) << error.Message;
        runtime.FlushLifecycleRequests();
        (void)runtime.BeginResidencyProcessing();
        runtime.FinalizeResidencyProcessing();
    };
    import(kRoom, ZoneWith({ { kRoomAperture, At(Vec3d(0.0f, 1.0f, 0.0f)) } }));
    import(kHall, ZoneWith({ { kHallAperture, At(Vec3d(40.0f, 1.0f, 0.0f), 90.0f) } }));
    EntityBuildPackage links;
    EXPECT_TRUE(links.AddComponent<WorldLink>(links.CreateEntity(),
                                              Link(LinkId{ 0xe1 }, kRoom, kRoomAperture, kHall, kHallAperture)));
    ZoneImportError error;
    ASSERT_TRUE(ImportPackageIntoPartition(pair.Authority, pair.Schema, links, PersistentStoragePartition,
                                           ZoneStateScope{}, &error))
        << error.Message;
    RegisterEngineZoneRules(pair.Authority);
    ResolvedLinks& resolved = pair.Authority.AddResource<ResolvedLinks>();
    resolved.Update(runtime);
    ASSERT_EQ(resolved.Active().size(), 1u);

    StubPrefabSpawner authorityPrefabs;
    StubPrefabSpawner clientPrefabs;
    authorityPrefabs.Register(kBolt, BuildBolt);
    clientPrefabs.Register(kBolt, BuildBolt);
    ReplicationInterpolation interpolation;
    PhysicsWorld physics;
    ProjectileSystem system(pair.Authority,
                            ProjectileSystem::Services{ .Physics = &physics, .Prefabs = &authorityPrefabs });
    const EntityId shooter = pair.Authority.CreateEntity(PersistentStoragePartition);
    pair.Authority.AddComponent<NetReplicated>(shooter);
    pair.Authority.AddComponent<LocalTransform>(shooter, LocalTransform{});

    EngineConfig config;
    RuntimeFrameLoop frames;
    StoragePartitionSet logic;
    logic.Add(PersistentStoragePartition);
    const EntityId bolt = system.Launch(ProjectileLaunch{ .Prefab = kBolt,
                                                          .Instigator = shooter,
                                                          .Origin = Vec3d(0.0f, 1.0f, -1.5f),
                                                          .Direction = Vec3d(0.0f, 0.0f, 1.0f),
                                                          .Tick = 1 });
    ASSERT_TRUE(bolt.IsValid());
    // 1 m a tick from 1.5 m in front of the room's aperture: it crosses halfway through
    // the second tick, between the snapshots of the first and the third.
    for (std::uint64_t tick = 1; tick <= 3; ++tick)
    {
        FixedLogicContext fixed{ .Config = config,
                                 .Runtime = frames,
                                 .Time = FixedSimTime{ .DeltaSeconds = 0.1, .TickIndex = tick },
                                 .Entities = pair.Authority,
                                 .Partitions = logic };
        system.FixedLogic(fixed);
        if (tick % 2 == 1)
            pair.Replicate(tick, clientPrefabs, interpolation);
    }
    ASSERT_EQ(RelocationSerialOf(pair.Authority, bolt), 1u) << "the authority relocated it through the link";

    const EntityId mirror = pair.Mirror(bolt);
    ASSERT_TRUE(mirror.IsValid());
    for (std::uint64_t tick = 1; tick <= 3; ++tick)
    {
        const std::optional<ReplicationInterpolation::PresentedPose> presented = interpolation.Present(mirror, tick);
        ASSERT_TRUE(presented.has_value()) << tick;
        const Vec3d at = presented->Pose.Value.Position;
        EXPECT_TRUE(presented->With.Serial.Value == 0 ? at.X < 1.0f && at.Z < 0.0f : at.X > 30.0f)
            << "tick " << tick << " drew it at " << at.X << ", " << at.Z << " under serial " << presented->With.Serial.Value;
    }
    EXPECT_GT(interpolation.HeldAcrossRelocation(), 0u) << "the two samples around the crossing were not blended";
}
