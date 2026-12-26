// A projectile launched on the authority reaches a client as the prefab it was
// built from, carrying who launched it as the client knows that entity and the
// ticks it flew between, and goes when the authority lets it go. The client
// never receives, and never runs, the authority's working state.

#include <gtest/gtest.h>

#include "ReplicatedPair.h"
#include "StubPrefabSpawner.h"
#include "../support/TurnedUps.h"
#include "../support/LinkedZonesFixture.h"

#include <abilities/AbilityCueLog.h>
#include <core/config/EngineConfig.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/World.h>
#include <ecs/WorldComponentSchema.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <net/NetReplicationComponents.h>
#include <net/NetSpawnPrefab.h>
#include <net/ReplicationInterpolation.h>
#include <physics/PhysicsWorld.h>
#include <projectile/Projectile.h>
#include <projectile/ProjectileState.h>
#include <projectile/ProjectileSystem.h>
#include <render/StaticMeshComponent.h>
#include <runtime/RuntimeFrameLoop.h>
#include <world/GravityFrame.h>
#include <world/relocation/RelocationSerial.h>
#include <world/transform/TransformComponents.h>
#include <zone/ResolvedLinks.h>
#include <zone_rules/EngineZoneRules.h>
#include <zone/ZonePackageImporter.h>

#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace
{
const AssetId kBolt{ 0xB017 };

std::vector<EntityId> BuildBolt(World& world, StoragePartitionId partition)
{
    Projectile projectile;
    projectile.Speed = 10.0f;
    projectile.Lifetime = 0.3f;
    if (const GameplayTagRegistry* tags = world.TryGetResource<GameplayTagRegistry>())
        projectile.ImpactCue = tags->FindTag("cue.struck");
    const EntityId root = world.CreateEntity(partition);
    world.AddComponent<LocalTransform>(root, LocalTransform{});
    world.AddComponent<WorldTransform>(root, WorldTransform{});
    world.AddComponent<StaticMeshComponent>(root, StaticMeshComponent{});
    world.AddComponent<Projectile>(root, projectile);
    return { root };
}
} // namespace

TEST(ProjectileReplication, AClientBuildsTheProjectilesPrefabAndKnowsWhoLaunchedItAndWhenItFlew)
{
    ReplicatedPair pair;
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

namespace
{
// A bolt that crosses from a room into a hall halfway through its second tick, between the snapshots of the first and
// the third.
struct BoltSeenThroughALink
{
    explicit BoltSeenThroughALink(const Transform3f& hallDoor, LinkGravity gravity, const Quatf& shooterStands)
    {
        using namespace linked_zones;
        constexpr ZoneId kRoom{ 0x81 };
        constexpr ZoneId kHall{ 0x82 };
        constexpr PersistentEntityId kRoomAperture{ 0x10 };
        constexpr PersistentEntityId kHallAperture{ 0x20 };
        RuntimeWorld& runtime = *Machines.Runtime;
        World& authority = Machines.Authority;
        ImportPlayedZone(runtime, Machines.Schema, kRoom, ZoneWith({ { kRoomAperture, At(Vec3d(0.0f, 1.0f, 0.0f)) } }));
        ImportPlayedZone(runtime, Machines.Schema, kHall, ZoneWith({ { kHallAperture, hallDoor } }));
        WorldLink link = Link(LinkId{ 0xe1 }, kRoom, kRoomAperture, kHall, kHallAperture);
        link.Gravity = gravity;
        AuthorLinks(runtime, Machines.Schema, { link });
        RegisterEngineZoneRules(authority);
        ResolvedLinks& resolved = authority.AddResource<ResolvedLinks>();
        resolved.Update(runtime);
        EXPECT_EQ(resolved.Active().size(), 1u);

        AuthorityPrefabs.Register(kBolt, BuildBolt);
        ClientPrefabs.Register(kBolt, BuildBolt);
        System.emplace(authority, ProjectileSystem::Services{ .Physics = &Physics, .Prefabs = &AuthorityPrefabs });
        for (World* world : { &authority, &Machines.Client })
            (void)world->AddResource<GameplayTagRegistry>().RegisterTag("cue.struck");
        Shooter = authority.CreateEntity(PersistentStoragePartition);
        authority.AddComponent<NetReplicated>(Shooter);
        authority.AddComponent<LocalTransform>(Shooter, LocalTransform{});
        authority.AddComponent<AbilityCueLog>(Shooter, AbilityCueLog{});
        authority.AddComponent<GravityFrame>(Shooter, GravityFrame{});
        EXPECT_TRUE(SetGravityFrame(authority, Shooter, shooterStands, { "test" }));
        Bolt = System->Launch(ProjectileLaunch{ .Prefab = kBolt,
                                                .Instigator = Shooter,
                                                .Origin = Vec3d(0.0f, 1.0f, -1.5f),
                                                .Direction = Vec3d(0.0f, 0.0f, 1.0f),
                                                .Tick = 1 });
        EXPECT_TRUE(Bolt.IsValid());
    }

    void FlyTick(std::uint64_t tick)
    {
        StoragePartitionSet logic;
        logic.Add(PersistentStoragePartition);
        FixedLogicContext fixed{ .Config = Config,
                                 .Runtime = Frames,
                                 .Time = FixedSimTime{ .DeltaSeconds = 0.1, .TickIndex = tick },
                                 .Entities = Machines.Authority,
                                 .Partitions = logic };
        System->FixedLogic(fixed);
    }

    void Send(std::uint64_t tick) { Machines.Replicate(tick, ClientPrefabs, Interpolation); }

    [[nodiscard]] GravityFrame FrameOnTheAuthority() const { return GravityFrameOf(Machines.Authority, Bolt); }

    ReplicatedPair Machines{ true };
    StubPrefabSpawner AuthorityPrefabs;
    StubPrefabSpawner ClientPrefabs;
    ReplicationInterpolation Interpolation;
    PhysicsWorld Physics;
    std::optional<ProjectileSystem> System;
    EngineConfig Config;
    RuntimeFrameLoop Frames;
    EntityId Shooter;
    EntityId Bolt;
};
} // namespace

TEST(ProjectileReplication, AMirroredProjectileCrossingALinkIsHeldAcrossItsSerialChangeAndNeverDrawnBetween)
{
    BoltSeenThroughALink seen(linked_zones::At(Vec3d(40.0f, 1.0f, 0.0f), 90.0f), LinkGravity::Preserved,
                              Quatf::Identity());
    for (std::uint64_t tick = 1; tick <= 3; ++tick)
    {
        seen.FlyTick(tick);
        if (tick % 2 == 1)
            seen.Send(tick);
    }
    ASSERT_EQ(RelocationSerialOf(seen.Machines.Authority, seen.Bolt), 1u)
        << "the authority relocated it through the link";

    const EntityId mirror = seen.Machines.Mirror(seen.Bolt);
    ASSERT_TRUE(mirror.IsValid());
    for (std::uint64_t tick = 1; tick <= 3; ++tick)
    {
        const std::optional<ReplicationInterpolation::PresentedPose> presented = seen.Interpolation.Present(mirror, tick);
        ASSERT_TRUE(presented.has_value()) << tick;
        const Vec3d at = presented->Pose.Value.Position;
        EXPECT_TRUE(presented->With.Serial.Value == 0 ? at.X < 1.0f && at.Z < 0.0f : at.X > 30.0f)
            << "tick " << tick << " drew it at " << at.X << ", " << at.Z << " under serial " << presented->With.Serial.Value;
    }
    EXPECT_GT(seen.Interpolation.HeldAcrossRelocation(), 0u) << "the two samples around the crossing were not blended";
    EXPECT_FALSE(seen.Machines.Client.HasComponent<GravityFrame>(mirror)) << "nobody's gravity is turned";
}

TEST(ProjectileReplication, AMirroredProjectileFallsTheWayItsLauncherDoes)
{
    BoltSeenThroughALink seen(linked_zones::At(Vec3d(40.0f, 1.0f, 0.0f), 90.0f), LinkGravity::Preserved,
                              Quatf::FromPitchYawRollDegrees(Vec3d(0.0f, 0.0f, 90.0f)));
    seen.FlyTick(1);
    seen.Send(1);
    const EntityId mirror = seen.Machines.Mirror(seen.Bolt);
    ASSERT_TRUE(seen.Machines.Client.HasComponent<GravityFrame>(mirror));
    EXPECT_TRUE(SameFrameBytes(GravityFrameOf(seen.Machines.Client, mirror), seen.FrameOnTheAuthority()));
}

TEST(ProjectileReplication, AMirroredProjectileTakesTheGravityOfALinkWithTheTickItIsDrawnPastIt)
{
    const Transform3f onAWall{ Vec3d(40.0f, 1.0f, 0.0f), Quatf::FromPitchYawRollDegrees(Vec3d(0.0f, 0.0f, 90.0f)),
                               Vec3d::One() };
    BoltSeenThroughALink seen(onAWall, LinkGravity::Carried, Quatf::Identity());
    seen.FlyTick(1);
    seen.Send(1);
    const EntityId mirror = seen.Machines.Mirror(seen.Bolt);
    EXPECT_FALSE(seen.Machines.Client.HasComponent<GravityFrame>(mirror));
    seen.FlyTick(2);
    seen.FlyTick(3);
    seen.Send(3);
    ASSERT_FALSE(FallsAsTheWorldDoes(seen.FrameOnTheAuthority()));
    for (std::uint64_t tick = 1; tick <= 3; ++tick)
    {
        const std::optional<ReplicationInterpolation::PresentedPose> presented = seen.Interpolation.Present(mirror, tick);
        ASSERT_TRUE(presented.has_value()) << tick;
        const bool isPast = presented->With.Serial.Value == 1;
        EXPECT_TRUE(SameFrameBytes(presented->With.Frame, isPast ? seen.FrameOnTheAuthority() : GravityFrame{})) << tick;
        EXPECT_EQ(isPast, tick == 3) << tick;
    }
    EXPECT_TRUE(seen.Machines.Client.HasComponent<GravityFrame>(mirror)) << "there to be written when it is drawn past";
}

// It goes off past the link, after whoever fired it has turned over and before that is known here.
TEST(ProjectileReplication, WhatAShotsEndShowsFallsHereAsTheShotDidThere)
{
    const Quatf wall = Quatf::FromPitchYawRollDegrees(Vec3d(0.0f, 0.0f, 90.0f));
    const Quatf ceiling = Quatf::FromPitchYawRollDegrees(Vec3d(180.0f, 0.0f, 0.0f));
    const Transform3f onAWall{ Vec3d(40.0f, 1.0f, 0.0f), wall, Vec3d::One() };
    struct Fired
    {
        const char* Name;
        LinkGravity Link;
        Quatf From;
        Quatf TurnsTo;
        Quatf Falls;
    };
    const Quatf floor = Quatf::Identity();
    for (const Fired& fired : { Fired{ "from the floor, carried to a wall", LinkGravity::Carried, floor, ceiling, wall },
                                Fired{ "from the floor, its own way kept", LinkGravity::Preserved, floor, ceiling, floor },
                                Fired{ "from a wall, its own way kept", LinkGravity::Preserved, wall, floor, wall } })
    {
        SCOPED_TRACE(fired.Name);
        BoltSeenThroughALink seen(onAWall, fired.Link, fired.From);
        World& authority = seen.Machines.Authority;
        for (std::uint64_t tick = 1; tick <= 5; ++tick)
        {
            seen.FlyTick(tick);
            if (tick == 2)
            {
                ASSERT_TRUE(SetGravityFrame(authority, seen.Shooter, fired.TurnsTo, { "test" }));
            }
            seen.Send(tick);
        }
        ASSERT_EQ(RelocationSerialOf(authority, seen.Bolt), 1u);

        const AbilityCueLog& made = *std::as_const(authority).TryGet<AbilityCueLog>(seen.Shooter);
        const AbilityCueLog* arrived =
            std::as_const(seen.Machines.Client).TryGet<AbilityCueLog>(seen.Machines.Mirror(seen.Shooter));
        ASSERT_NE(arrived, nullptr);
        ASSERT_EQ(made.Entries[1].Seq, 1u) << "it went off";
        ASSERT_EQ(arrived->Entries[1].Seq, 1u);
        const Vec3d up = UpOf(GravityFrameTurnedBy(fired.Falls));
        EXPECT_LT((UpOf(arrived->Entries[1].GravityFrame) - up).Magnitude(), 1.0e-5f);
        EXPECT_TRUE(SameFrameBytes(arrived->Entries[1].GravityFrame, made.Entries[1].GravityFrame));
    }
}
