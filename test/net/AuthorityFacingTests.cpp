// A player's facing on the machine that drives it, when the authority decides it: where it spawns and where
// pawn.return_to_start puts it back (docs/gameplay/pawn-kit.md, "Where"; docs/plans/networking.md, section 7.5).

#include "../support/AngleBetween.h"
#include "StubPrefabSpawner.h"

#include <app/GameContexts.h>
#include <authored/VerbInvocation.h>
#include <controller/Aim.h>
#include <controller/AimFacingSystem.h>
#include <controller/LookOrientation.h>
#include <core/config/EngineConfig.h>
#include <ecs/StoragePartitionSet.h>
#include <ecs/WorldComponentSchema.h>
#include <gameplay_tags/GameplayTagContainer.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <input/InputActionState.h>
#include <net/ClientPrediction.h>
#include <net/NetOwnership.h>
#include <net/NetPlayerCommand.h>
#include <net/NetReplicationComponents.h>
#include <net/NetSpawnPrefab.h>
#include <net/NetClientClock.h>
#include <net/PawnCommandCapture.h>
#include <net/PeerCommandRuntime.h>
#include <net/ReplicationChangeStore.h>
#include <net/ReplicationSnapshot.h>
#include <pawn/PawnKit.h>
#include <pawn/PawnVerbs.h>
#include <pawn/PlayerStart.h>
#include <prediction/PawnStateReplay.h>
#include <runtime/RuntimeFrameLoop.h>
#include <time/SimClock.h>
#include <world/ComponentRegistrar.h>
#include <world/GravityFrame.h>
#include <world/RuntimeComponentSchema.h>
#include <world/RuntimeWorld.h>
#include <world/SimulationAuthority.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/relocation/Relocation.h>
#include <world/relocation/RelocationSerial.h>
#include <world/relocation/RelocationTurns.h>
#include <world/transform/TransformComponents.h>
#include <world/transform/TransformHistory.h>

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <numbers>
#include <span>
#include <vector>

namespace
{
    constexpr float kDt = 1.0f / 60.0f;
    constexpr PeerId kPeer{ 3 };
    constexpr AssetId kPawnPrefab{ 41u };
    constexpr float kQuarter = std::numbers::pi_v<float> / 2.0f;
    // A small turn's worth: what a yaw carried through a quaternion or two rounds to.
    constexpr float kSameFacing = 1.0e-4f;
    // The owner's body is the authority's after a correction, a rotation sent in 12 bits a component.
    constexpr float kWireFacing = 1.5e-3f;
    // Ticks between the owner sampling a command and the authority running it.
    constexpr std::uint64_t kLatency = 3;

    struct Tables
    {
        Tables()
        {
            ComponentRegistrar components(&Schema, nullptr, &Layout);
            RegisterEngineComponents(components);
            Schema.Seal();
            Layout.Seal();
        }

        WorldComponentSchema Schema;
        ReplicationLayout Layout;
    };

    // What the pawn prefab makes, on either machine.
    EntityId BuildPawn(World& world, StoragePartitionId partition)
    {
        const EntityId pawn = world.CreateEntity(partition);
        world.AddComponent<LocalTransform>(pawn, LocalTransform{});
        world.AddComponent<WorldTransform>(pawn, WorldTransform{});
        world.AddComponent<WorldTransformHistory>(pawn, WorldTransformHistory{});
        world.AddComponent<LookOrientation>(pawn, LookOrientation{});
        world.AddComponent<AimFacing>(pawn);
        return pawn;
    }

    float FacingError(const Quatf& rotation, float yaw)
    {
        return AngleBetween(rotation, StandingRotation(GravityFrame{}, yaw));
    }

    float AimError(const LookOrientation& look, float yaw)
    {
        return FacingError(StandingRotation(GravityFrame{}, look.Yaw), yaw);
    }

    struct Datagram
    {
        std::array<std::byte, 256> Bytes{};
        std::size_t Size = 0;

        explicit Datagram(const NetCommandRecord& record)
        {
            NetPlayerCommand command;
            command.RecordCount = 1;
            command.Records[0] = record;
            Bytes[0] = static_cast<std::byte>(NetPayloadKind::Command);
            NetBitWriter writer(std::span<std::byte>(Bytes).subspan(1));
            Size = NetEncodePlayerCommand(command, writer) == 0 ? 0 : 1 + writer.BytesWritten();
        }
    };

    // An authority and the client of peer kPeer, a snapshot carried between them every tick and each command
    // run kLatency ticks after the client took it.
    struct Session : Tables
    {
        Session()
            : Host(Schema)
            , Client(Schema)
        {
            World& host = Host.Entities();
            InstallPawnVocabulary(host);
            host.AddResource<InputActionState>().Configure(1);
            Client.Entities().AddResource<SimulationAuthority>(SimulationAuthority{ .Authoritative = false });
            Prefabs.Register(kPawnPrefab, [](World& world, StoragePartitionId partition) {
                return std::vector<EntityId>{ BuildPawn(world, partition) };
            });
            Prediction.Bind(Layout);
            // Both machines count the same ticks here.
            Clock.SetWantedLead(0);
            Clock.Join(100, 100, 0, kDt);
            Partitions.Add(PersistentStoragePartition);
        }

        EntityId PlaceStart(const Vec3d& at, float yaw)
        {
            World& host = Host.Entities();
            const EntityId start = host.CreateEntity();
            const Transform3f pose{ at, StandingRotation(GravityFrame{}, yaw), Vec3d::One() };
            host.AddComponent<LocalTransform>(start, LocalTransform{ pose });
            host.AddComponent<WorldTransform>(start, WorldTransform{ pose });
            host.AddComponent<PersistentIdComponent>(start, PersistentIdComponent{ PersistentEntityId{ 0x51 } });
            host.AddComponent<ArrivalPoint>(start);
            GameplayTagContainer tags;
            (void)tags.GrantBaseline(host.GetResource<GameplayTagRegistry>().FindTag(kPlayerStartTag));
            host.AddComponent<GameplayTagContainer>(start, tags);
            return start;
        }

        // What the body spawns do for a peer's participant: the prefab, turned as the kit prepares it when the
        // spawn names a facing, then given to the peer.
        void SpawnPawn(const Vec3d& at, std::optional<float> facing)
        {
            World& host = Host.Entities();
            HostPawn = BuildPawn(host, StoragePartitionId::Default());
            host.TryGet<LocalTransform>(HostPawn)->Value.Position = at;
            host.AddComponent<NetReplicated>(HostPawn);
            host.AddComponent<NetSpawnPrefab>(HostPawn, NetSpawnPrefab{ .Scene = kPawnPrefab });
            if (facing)
            {
                EXPECT_EQ(FaceYaw(host, HostPawn, *facing), RelocationOutcome::Relocated);
            }
            NetSetOwner(host, HostPawn, kPeer);
        }

        EntityId ClientPawn() const
        {
            const NetEntityId id = Identity.TryFind(HostPawn);
            return id.IsValid() ? ClientIdentity.TryResolve(id) : EntityId{};
        }

        FixedLogicContext Context(World& world, std::uint64_t tick)
        {
            return FixedLogicContext{ .Config = Config,
                                      .Runtime = Frames,
                                      .Time = FixedSimTime{ .DeltaSeconds = kDt, .TickIndex = tick },
                                      .Entities = world,
                                      .Partitions = Partitions };
        }

        // The owner's tick: the player turns, the command is taken, the body faces the aim.
        void ClientTick(std::uint64_t tick, float turn)
        {
            World& client = Client.Entities();
            const EntityId pawn = ClientPawn();
            if (!pawn.IsValid() || Prediction.Predicted() != pawn)
                return;
            client.TryGet<LookOrientation>(pawn)->Yaw += turn;
            FixedLogicContext context = Context(client, tick);
            Capture.FixedLogic(context);
            ClientFacing.FixedLogic(context);
            Sampled[tick] = Prediction.Commands().Recent(0);
        }

        // The authority's tick: the command that arrived, the body facing it, the snapshot out and applied.
        void HostTick(std::uint64_t tick)
        {
            World& host = Host.Entities();
            const auto sampled = tick >= kLatency ? Sampled.find(tick - kLatency) : Sampled.end();
            if (sampled != Sampled.end())
            {
                const Datagram datagram(WireRecordOf(sampled->second));
                ASSERT_TRUE(Commands.Receive(kPeer, std::span<const std::byte>(datagram.Bytes).subspan(0, datagram.Size)));
                LastServed = sampled->second.Tick;
            }
            Commands.Feed(host, tick);
            FixedLogicContext context = Context(host, tick);
            HostFacing.FixedLogic(context);
            Replicate(tick);
        }

        void Replicate(std::uint64_t tick)
        {
            Changes.Update(Host.Entities(), Layout, Identity, ++Generation);
            SnapshotWriteRequest write;
            write.Changes = &Changes;
            write.Layout = &Layout;
            write.Peer = &Peer;
            write.OwnerPeer = kPeer.Value;
            write.Tick = tick;
            write.Sequence = Peer.NextSnapshotSequence();
            write.CommandAck = LastServed;
            const SnapshotWriteResult written = ReplicationWriteSnapshot(write, std::span(Scratch));
            ASSERT_TRUE(written.Ok);

            SnapshotApplyRequest apply;
            apply.Target = &Client.Entities();
            apply.Schema = &Schema;
            apply.Layout = &Layout;
            apply.Identity = &ClientIdentity;
            apply.Prefabs = &Prefabs;
            apply.Prediction = &Prediction;
            const SnapshotApplyResult applied =
                ReplicationApplySnapshot(apply, std::span(Scratch).subspan(0, written.BytesWritten));
            ASSERT_TRUE(applied.Ok()) << SnapshotApplyErrorToString(applied.Error);
            if (Acknowledge && applied.Complete())
            {
                ClientAck.Observe(applied.Sequence);
                Peer.Acknowledge(ClientAck);
            }
            if (applied.ReconcilePredicted)
            {
                PawnReplayRequest replay;
                replay.Entities = &Client.Entities();
                replay.Schema = &Schema;
                replay.Prediction = &Prediction;
                replay.AckTick = applied.CommandAck;
                replay.FixedDeltaSeconds = kDt;
                (void)ReplayPawnState(replay);
            }
            // What the engine's projection does once a snapshot says the client drives the pawn.
            if (const EntityId pawn = ClientPawn(); pawn.IsValid() && Prediction.Predicted() != pawn)
                Prediction.SetPredicted(pawn);
        }

        // Each tick the client runs, then the authority. `turn` is what the player turns by on each.
        void Run(std::uint64_t ticks, float turn = 0.0f)
        {
            for (std::uint64_t i = 0; i < ticks; ++i, ++Tick)
            {
                ClientTick(Tick, turn);
                HostTick(Tick);
                if (WatchHost)
                    HostAims.push_back(Host.Entities().TryGet<LookOrientation>(HostPawn)->Yaw);
            }
        }

        const LookOrientation& HostLook() { return *Host.Entities().TryGet<LookOrientation>(HostPawn); }
        const LookOrientation& ClientLook() { return *Client.Entities().TryGet<LookOrientation>(ClientPawn()); }
        Quatf HostBody() { return Host.Entities().TryGet<LocalTransform>(HostPawn)->Value.Rotation; }
        Quatf ClientBody() { return Client.Entities().TryGet<LocalTransform>(ClientPawn())->Value.Rotation; }

        RuntimeWorld Host;
        RuntimeWorld Client;
        EntityId HostPawn;
        FixedSimulationLoop HostClock;

        ReplicationAuthorityIdentity Identity;
        ReplicationChangeStore Changes;
        std::uint64_t Generation = 0;
        ReplicationPeerState Peer;
        ReplicationClientIdentity ClientIdentity;
        NetSnapshotAck ClientAck;
        bool Acknowledge = true;
        StubPrefabSpawner Prefabs;
        std::vector<std::byte> Scratch = std::vector<std::byte>(64 * 1024);

        EngineConfig Config;
        RuntimeFrameLoop Frames;
        StoragePartitionSet Partitions;
        ClientPrediction Prediction;
        NetClientClock Clock;
        PawnCommandCaptureSystem Capture{ Prediction, Clock };
        AimFacingSystem ClientFacing;
        AimFacingSystem HostFacing;
        PeerCommandRuntime Commands;

        std::map<std::uint64_t, PawnCommandTick> Sampled;
        std::uint64_t LastServed = 0;
        std::uint64_t Tick = 0;
        bool WatchHost = false;
        std::vector<float> HostAims;
    };
}

TEST(AuthorityFacing, APeerSpawnedAtATurnedStartFacesItOnItsOwnMachineAndTheAuthoritys)
{
    Session session;
    session.SpawnPawn(Vec3d(4.0f, 1.0f, 0.0f), kQuarter);
    session.Run(4 * kLatency);

    ASSERT_TRUE(session.ClientPawn().IsValid());
    ASSERT_EQ(session.Prediction.Predicted(), session.ClientPawn());
    EXPECT_LT(AimError(session.ClientLook(), kQuarter), kSameFacing) << "the owner starts from the authority's aim";
    EXPECT_LT(FacingError(session.ClientBody(), kQuarter), kWireFacing);
    EXPECT_LT(AimError(session.HostLook(), kQuarter), kSameFacing) << "the owner's commands keep it";
    EXPECT_LT(FacingError(session.HostBody(), kQuarter), kSameFacing);
}

// The owner's own aim is not handed back to it: once it holds its pawn, an introduction sent again while its
// acknowledgement is on the way leaves the aim the player has turned since.
TEST(AuthorityFacing, AnOwnerTurningBeforeItsAcknowledgementArrivesKeepsItsTurn)
{
    Session session;
    session.SpawnPawn(Vec3d(4.0f, 1.0f, 0.0f), kQuarter);
    session.Acknowledge = false;
    session.Run(1);
    session.Run(kLatency, 0.1f);
    EXPECT_NEAR(session.ClientLook().Yaw, kQuarter + 0.1f * kLatency, kSameFacing);
}

TEST(AuthorityFacing, ReturnToStartTurnsAPeersPawnOnItsOwnMachineAndTheAuthoritys)
{
    Session session;
    (void)session.PlaceStart(Vec3d(4.0f, 1.0f, 0.0f), kQuarter);
    session.SpawnPawn(Vec3d(-6.0f, 1.0f, 2.0f), std::nullopt);
    session.Run(4 * kLatency);
    ASSERT_LT(AimError(session.ClientLook(), 0.0f), kSameFacing);
    const std::uint32_t serialBefore = RelocationSerialOf(session.Host.Entities(), session.HostPawn);

    PawnOperations pawns(session.Host.Entities(), session.HostClock);
    ASSERT_EQ(pawns.ReturnToStart({}, session.HostPawn), VerbAdmission::Accepted);
    EXPECT_NE(RelocationSerialOf(session.Host.Entities(), session.HostPawn), serialBefore);
    session.WatchHost = true;
    session.Run(4 * kLatency);

    for (std::size_t tick = 0; tick < session.HostAims.size(); ++tick)
        EXPECT_LT(AimError(LookOrientation{ .Yaw = session.HostAims[tick] }, kQuarter), kSameFacing)
            << "tick " << tick << " after the turn: a command taken before the owner heard of it turned it back";
    EXPECT_LT(AimError(session.ClientLook(), kQuarter), kSameFacing) << "the owner is turned once";
    EXPECT_LT(FacingError(session.ClientBody(), kQuarter), kWireFacing);
    EXPECT_LT(FacingError(session.HostBody(), kQuarter), kSameFacing);
}

// What the player turned while the turn was on its way is kept on both machines, on top of the start's facing.
TEST(AuthorityFacing, ATurnThePlayerMadeWhileTheAuthoritysWasOnItsWayIsKept)
{
    Session session;
    (void)session.PlaceStart(Vec3d(4.0f, 1.0f, 0.0f), kQuarter);
    session.SpawnPawn(Vec3d(-6.0f, 1.0f, 2.0f), std::nullopt);
    session.Run(4 * kLatency);

    PawnOperations pawns(session.Host.Entities(), session.HostClock);
    ASSERT_EQ(pawns.ReturnToStart({}, session.HostPawn), VerbAdmission::Accepted);
    session.Run(kLatency, 0.05f);
    session.Run(4 * kLatency);

    const float turned = 0.05f * kLatency;
    EXPECT_LT(AimError(session.ClientLook(), kQuarter + turned), kSameFacing);
    EXPECT_LT(AimError(session.HostLook(), kQuarter + turned), kSameFacing);
    EXPECT_LT(FacingError(session.HostBody(), kQuarter + turned), kSameFacing);
}

// The authority's own player has no owner to tell: its aim and body turn at once, and nothing is kept for one.
TEST(AuthorityFacing, ReturnToStartTurnsTheAuthoritysOwnPlayerAtOnce)
{
    Session session;
    (void)session.PlaceStart(Vec3d(4.0f, 1.0f, 0.0f), kQuarter);
    World& host = session.Host.Entities();
    const EntityId own = BuildPawn(host, StoragePartitionId::Default());
    host.TryGet<LookOrientation>(own)->Pitch = 0.3f;

    PawnOperations pawns(host, session.HostClock);
    ASSERT_EQ(pawns.ReturnToStart({}, own), VerbAdmission::Accepted);
    EXPECT_LT(AimError(*host.TryGet<LookOrientation>(own), kQuarter), kSameFacing);
    EXPECT_FLOAT_EQ(host.TryGet<LookOrientation>(own)->Pitch, 0.3f);
    EXPECT_LT(FacingError(host.TryGet<LocalTransform>(own)->Value.Rotation, kQuarter), kSameFacing);
    EXPECT_FALSE(host.HasComponent<RelocationTurns>(own));
}
