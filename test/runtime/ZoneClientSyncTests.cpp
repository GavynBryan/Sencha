#include "CapturedLog.h"

#include <core/logging/LoggingProvider.h>
#include <core/serialization/Serialize.h>
#include <ecs/WorldComponentSchema.h>
#include <math/MathSchemas.h>
#include <net/LoopbackTransport.h>
#include <net/NetProtocol.h>
#include <net/NetReplicationComponents.h>
#include <net/NetSession.h>
#include <net/NetZoneScope.h>
#include <net/PawnCommandRing.h>
#include <net/PeerCommandRuntime.h>
#include <net/ReplicationLayout.h>
#include <net/ReplicationRuntime.h>
#include <world/ComponentRegistrar.h>
#include <world/RuntimeComponentSchema.h>
#include <world/RuntimeWorld.h>
#include <world/SimulationAuthority.h>
#include <world/build/EntityBuildPackage.h>
#include <world/identity/PersistentEntityIndex.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <world/serialization/SceneSerializationContext.h>
#include <world/transform/TransformComponents.h>
#include <zone/WorldPartitionRuntime.h>
#include <zone/ZoneHunt.h>
#include <zone/ZoneHunting.h>
#include <zone/ZonePackageImporter.h>
#include <zone/ZoneRules.h>
#include <zone/ZoneStateLists.h>
#include <zone/ZoneStateMemory.h>
#include <zone/ZoneStateStore.h>

#include "FollowedFocus.h"
#include "ZoneDockFixture.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

//=============================================================================
// Two machines, one moving world
//
// An authority and a client over a loopback session, each importing the same
// zones, with grants, acks, snapshots and snapshot acknowledgements all going
// over the wire. The authority moves and destroys authored entities; the client
// must hold each where the authority does, never remake what is gone, and never
// lack what another zone holds. docs/zone/membership.md, "Client sync".
//=============================================================================

namespace
{
    constexpr ZoneId kRoom{ 0x71 };
    constexpr ZoneId kHall{ 0x72 };
    constexpr ZoneId kGate{ 0x73 };
    constexpr ZoneId kZones[] = { kRoom, kHall, kGate };
    // Outside scope control, as a level loaded whole is: every peer is sent it, loaded or not.
    constexpr ZoneId kAttic{ 0x74 };
    const LevelReference kLevel{ .Kind = LevelKind::World, .Name = "manor" };
    constexpr PersistentEntityId kCrate{ 0xC0 };
    constexpr PersistentEntityId kLid{ 0xC1 };
    constexpr PersistentEntityId kBarrel{ 0xBA };
    constexpr PersistentEntityId kStatue{ 0x5A };
    constexpr PersistentEntityId kLamp{ 0x1A };
    constexpr ZoneParticipation kEverything{ .Visible = true, .Physics = true, .Logic = true, .Audio = true };

    NetIdentity SyncIdentity()
    {
        return NetIdentity{ .ModuleFingerprint = 0x2c0e,
                            .ReplicationTableHash = 0x5e7c,
                            .WorldIdentity = 0,
                            .FixedTickRateMilliHz = 60000 };
    }

    PackageEntityId Authored(EntityBuildPackage& package, PersistentEntityId id, Vec3d at, bool replicated)
    {
        const PackageEntityId entity = package.CreateEntity();
        EXPECT_TRUE(package.AddComponent<PersistentIdComponent>(entity, { id }));
        EXPECT_TRUE(package.SetPersistentId(entity, id));
        if (replicated)
        {
            EXPECT_TRUE(package.AddComponent<NetReplicated>(entity, NetReplicated{}));
        }
        JsonValue::Object local;
        local.emplace_back("local", ToJson(Transform3f::Translation(at)));
        EXPECT_TRUE(package.SetSerializedComponent(entity, ResolveComponentTypeId<LocalTransform>(),
                                                   JsonValue(std::move(local))));
        return entity;
    }

    // The room authors a replicated crate with a lid on it and a replicated barrel; the hall and the
    // gate author a replicated bench each.
    EntityBuildPackage Package(ZoneId zone)
    {
        EntityBuildPackage package;
        if (zone != kRoom)
        {
            (void)Authored(package, PersistentEntityId{ 0xB000 + zone.Value }, Vec3d{}, true);
            return package;
        }
        const PackageEntityId crate = Authored(package, kCrate, Vec3d{ 1.0, 0.0, 1.0 }, true);
        const PackageEntityId lid = Authored(package, kLid, Vec3d{ 0.0, 0.5, 0.0 }, false);
        EXPECT_TRUE(package.SetParent(lid, crate));
        (void)Authored(package, kBarrel, Vec3d{ 3.0, 0.0, 1.0 }, true);
        return package;
    }

    // What the level imports into the persistent partition: a replicated statue and a lamp nothing replicates.
    EntityBuildPackage WorldScene()
    {
        EntityBuildPackage package;
        (void)Authored(package, kStatue, Vec3d{ 0.0, 0.0, -4.0 }, true);
        (void)Authored(package, kLamp, Vec3d{ 2.0, 0.0, -4.0 }, false);
        return package;
    }

    // One machine's world, its tables, and what it uses to import and to talk.
    struct Machine
    {
        explicit Machine(LoopbackNetwork& network, bool authority)
            : Log(Logging.AddSink<CapturedLog>())
            , Context(Logging)
            , Schema(MakeSchema(Serializers, Layout))
            , Runtime(Schema)
            , Transport(network)
            , Session(Transport)
        {
            World& world = Runtime.Entities();
            world.SetResource(ZoneStateSerialization{ .Serializers = &Serializers, .Context = &Context });
            world.GetResource<ZoneStateStore>().KeepLevelState(true);
            if (!authority)
                world.SetResource(SimulationAuthority{ .Authoritative = false });
        }

        static WorldComponentSchema MakeSchema(ComponentSerializerRegistry& serializers, ReplicationLayout& layout)
        {
            WorldComponentSchema schema;
            ComponentRegistrar registrar(&schema, &serializers, &layout);
            RegisterEngineComponents(registrar);
            schema.Seal();
            layout.Seal();
            return schema;
        }

        World& Entities() { return Runtime.Entities(); }
        ZoneStateStore& Store() { return Entities().GetResource<ZoneStateStore>(); }

        void Finish()
        {
            Runtime.FlushLifecycleRequests();
            (void)Runtime.BeginResidencyProcessing();
            Runtime.FinalizeResidencyProcessing();
        }

        void Import(ZoneId zone)
        {
            ZoneImportError error;
            ASSERT_TRUE(ImportZonePackage(Runtime, Schema, zone, Package(zone), Serializers, Context, kEverything,
                                          &error, Store().Scope(kLevel, zone)))
                << error.Message;
            Finish();
        }

        void ImportWorldScene()
        {
            const ZoneStateScope scope = Store().Scope(kLevel, kWorldSceneZone);
            ZoneImportError error;
            ASSERT_TRUE(ImportPackageIntoPartition(Entities(), Schema, WorldScene(), PersistentStoragePartition, scope,
                                                   Serializers, Context, &error))
                << error.Message;
            Runtime.SetPersistentStateScope(scope);
        }

        void Detach(ZoneId zone)
        {
            ASSERT_TRUE(Runtime.RequestDetach(zone));
            Finish();
        }

        EntityId Resolve(PersistentEntityId id)
        {
            return Entities().GetResource<PersistentEntityIndex>().TryResolve(id);
        }

        [[nodiscard]] std::size_t Live(PersistentEntityId id)
        {
            std::size_t count = 0;
            Entities().ForEachComponent<PersistentIdComponent>([&](EntityId, const PersistentIdComponent& identity) {
                count += identity.Id == id ? 1 : 0;
            });
            return count;
        }

        [[nodiscard]] bool In(EntityId entity, ZoneId zone)
        {
            return Entities().IsAlive(entity) && Runtime.ZoneOf(entity) == zone;
        }

        LoggingProvider Logging;
        CapturedLog& Log;
        ComponentSerializerRegistry Serializers;
        SceneSerializationContext Context;
        ReplicationLayout Layout;
        WorldComponentSchema Schema;
        RuntimeWorld Runtime;
        LoopbackTransport Transport;
        NetSession Session;
        ReplicationRuntime Replication;
        PeerCommandRuntime Commands;
        PawnCommandRing Ring;
    };

    class ZoneClientSyncTest : public ::testing::Test
    {
    protected:
        void SetUp() override
        {
            for (const ZoneId zone : { kRoom, kHall })
                Authority.Import(zone);
            Authority.ImportWorldScene();
            Client.ImportWorldScene();
            Authority.Replication.SetStreamedZones(kZones);
            Client.Replication.SetStreamedZones(kZones);
            ASSERT_TRUE(Authority.Session.Host(0, SyncIdentity()));
            ASSERT_TRUE(Client.Session.Connect(Authority.Session.LocalAddress(), SyncIdentity()));
            for (int frame = 0; frame < 30 && !Client.Session.IsConnected(); ++frame)
                Step();
            ASSERT_TRUE(Client.Session.IsConnected());
        }

        PeerId ClientPeer() const { return Authority.Session.ConnectedPeers().front(); }

        // One frame of both machines, in the order the engine runs it.
        void Step()
        {
            Now += 1.0 / 60.0;
            ++Tick;
            if (AuthorityFrame)
                AuthorityFrame();

            Authority.Session.SetLocalTick(Tick);
            for (const NetSession::Delivery& delivery : Authority.Session.Pump(Now))
            {
                if (delivery.Payload.empty())
                    continue;
                const auto kind = static_cast<NetPayloadKind>(delivery.Payload[0]);
                ZoneId zone;
                if (kind == NetPayloadKind::Command)
                {
                    EXPECT_TRUE(Authority.Commands.Receive(delivery.From, delivery.Payload));
                }
                else if (kind == NetPayloadKind::ZoneAck && NetDecodeZoneAck(delivery.Payload, zone))
                {
                    EXPECT_TRUE(Authority.Replication.AcknowledgeZone(delivery.From, zone));
                }
            }
            if (!Authority.Session.ConnectedPeers().empty())
            {
                const NetPeerZoneInterest interest{ .Peer = ClientPeer(), .Zones = Interest };
                (void)Authority.Replication.PublishZoneScope(Authority.Session, std::span{ &interest, 1 },
                                                             &Authority.Runtime);
            }
            Accounts = Authority.Replication.PublishZoneAccounts(Authority.Session, Authority.Runtime);
            (void)Authority.Replication.Publish(Authority.Session, Authority.Entities(), Authority.Layout, Tick,
                                                &Authority.Commands, &Authority.Runtime);
            Authority.Session.Flush(Now);

            Client.Session.SetLocalTick(Tick);
            for (const NetSession::Delivery& delivery : Client.Session.Pump(Now))
            {
                if (delivery.Payload.empty())
                    continue;
                NetZoneScopeUpdate update;
                if (static_cast<NetPayloadKind>(delivery.Payload[0]) == NetPayloadKind::ZoneScope)
                {
                    ASSERT_TRUE(NetDecodeZoneScopeUpdate(delivery.Payload, update));
                    Client.Replication.ApplyZoneScope(update, &Client.Runtime);
                    continue;
                }
                const SnapshotApplyResult applied =
                    Client.Replication.Apply(delivery.Payload, Client.Entities(), Client.Schema, Client.Layout,
                                             nullptr, nullptr, nullptr, &Client.Runtime);
                EXPECT_TRUE(applied.Ok()) << SnapshotApplyErrorToString(applied.Error);
                AuthoredDeferred += applied.AuthoredDeferred;
                ZoneMoves += applied.ZoneMoves;
            }
            StreamClient();
            (void)Client.Replication.AcknowledgeResidentZones(Client.Session, Client.Runtime);
            (void)Client.Commands.SendLocal(Client.Session, Client.Ring, Client.Replication.AppliedAck());
            Client.Session.Flush(Now);
        }

        // The client loads what it was granted, and what it wants for itself, and lets go of the rest.
        void StreamClient()
        {
            for (const ZoneId zone : { kRoom, kHall, kGate, kAttic })
            {
                const bool wanted = Client.Replication.LocalZones().StateOf(zone) != NetZoneScopeState::None
                    || std::ranges::find(LocalDemand, zone) != LocalDemand.end();
                const bool resident = Client.Runtime.IsZoneResident(zone);
                if (wanted && !resident)
                    Client.Import(zone);
                else if (!wanted && resident)
                    Client.Detach(zone);
            }
        }

        void Settle(int frames = 20)
        {
            for (int frame = 0; frame < frames; ++frame)
                Step();
        }

        void Offer(std::vector<ZoneId> zones)
        {
            std::ranges::sort(zones, {}, &ZoneId::Value);
            Interest = std::move(zones);
        }

        // Moves the crate into the hall, as the membership step does when it is pushed through the dock.
        void PushCrateIntoTheHall()
        {
            const EntityId crate = Authority.Resolve(kCrate);
            ASSERT_TRUE(crate.IsValid());
            Authority.Entities().TryGet<LocalTransform>(crate)->Value = Transform3f::Translation(Vec3d{ 9.0, 0.0, 2.0 });
            ASSERT_TRUE(Authority.Runtime.MoveEntityToZone(crate, kHall));
            ASSERT_TRUE(Authority.In(Authority.Resolve(kLid), kHall));
        }

        void ReturnCrateToTheRoom()
        {
            const EntityId crate = Authority.Resolve(kCrate);
            ASSERT_TRUE(crate.IsValid());
            Authority.Entities().TryGet<LocalTransform>(crate)->Value = Transform3f::Translation(Vec3d{ 1.0, 0.0, 1.0 });
            ASSERT_TRUE(Authority.Runtime.MoveEntityToZone(crate, kRoom));
        }

        // The client's copy of an authority entity, through the wire's identity.
        [[nodiscard]] EntityId MirrorOf(EntityId authority)
        {
            const NetEntityId id = Authority.Replication.AuthorityEntities().TryFind(authority);
            return id.IsValid() ? Client.Replication.ClientEntities().TryResolve(id) : EntityId{};
        }

        [[nodiscard]] std::size_t KnownToClient() const
        {
            const ReplicationPeerState* peer = Authority.Replication.PeerBaseline(
                Authority.Session.ConnectedPeers().front());
            if (peer == nullptr)
                return 0;
            return static_cast<std::size_t>(std::ranges::count_if(
                peer->All(), [](const auto& entry) { return entry.second.Floor != 0; }));
        }

        LoopbackNetwork Network;
        Machine Authority{ Network, true };
        Machine Client{ Network, false };
        std::vector<ZoneId> Interest;
        std::vector<ZoneId> LocalDemand;
        // What the authority's frame runs beyond the session, before it publishes.
        std::function<void()> AuthorityFrame;
        double Now = 0.0;
        std::uint64_t Tick = 1000;
        std::uint32_t AuthoredDeferred = 0;
        std::uint32_t ZoneMoves = 0;
        ReplicationRuntime::ZoneScopeStats Accounts;
    };
}

TEST_F(ZoneClientSyncTest, TheClientHoldsWhatTheAuthorityHolds)
{
    Offer({ kRoom, kHall });
    Settle();

    ASSERT_TRUE(Client.Runtime.IsZoneResident(kRoom));
    EXPECT_EQ(Client.Replication.LocalZones().StateOf(kRoom), NetZoneScopeState::Acked);
    EXPECT_EQ(MirrorOf(Authority.Resolve(kCrate)), Client.Resolve(kCrate))
        << "the client's own crate does not answer to the authority's";
    EXPECT_EQ(AuthoredDeferred, 0u);
    EXPECT_EQ(ZoneMoves, 0u) << "an authored entity at home was told its zone";
}

TEST_F(ZoneClientSyncTest, AMovedCrateIsInTheRightPartitionOnTheClient)
{
    Offer({ kRoom, kHall });
    Settle();
    const EntityId copy = Client.Resolve(kCrate);
    ASSERT_TRUE(Client.In(copy, kRoom));

    PushCrateIntoTheHall();
    Settle(4);

    EXPECT_TRUE(Client.In(copy, kHall)) << "the client's crate stayed in the room the authority moved it out of";
    EXPECT_TRUE(Client.In(Client.Resolve(kLid), kHall)) << "the lid on the crate was left behind";
    EXPECT_EQ(Client.Live(kCrate), 1u);
}

TEST_F(ZoneClientSyncTest, AMovedCrateSurvivesTheClientUnloadingItsOriginAndIsNotRemade)
{
    Offer({ kRoom, kHall });
    Settle();
    const EntityId copy = Client.Resolve(kCrate);
    PushCrateIntoTheHall();
    Settle(4);

    Offer({ kHall });
    Settle();
    ASSERT_FALSE(Client.Runtime.IsZoneResident(kRoom));
    EXPECT_TRUE(Client.In(copy, kHall)) << "the crate died with the room it left";
    EXPECT_EQ(MirrorOf(Authority.Resolve(kCrate)), copy);

    Offer({ kRoom, kHall });
    Settle();
    ASSERT_TRUE(Client.Runtime.IsZoneResident(kRoom));
    EXPECT_EQ(Client.Live(kCrate), 1u) << "the room made the crate again when it came back";
    EXPECT_TRUE(Client.In(copy, kHall));
    EXPECT_EQ(MirrorOf(Authority.Resolve(kBarrel)), Client.Resolve(kBarrel))
        << "what stayed in the room was not bound again after it came back";
    EXPECT_EQ(AuthoredDeferred, 0u);
}

TEST_F(ZoneClientSyncTest, ADestroyedAuthoredEntityIsNotRemade)
{
    Offer({ kRoom, kHall });
    Settle();
    ASSERT_EQ(Client.Live(kBarrel), 1u);

    Authority.Entities().DestroyEntity(Authority.Resolve(kBarrel));
    Settle(4);
    EXPECT_EQ(Client.Live(kBarrel), 0u);

    Offer({ kHall });
    Settle();
    Offer({ kRoom, kHall });
    Settle();

    ASSERT_TRUE(Client.Runtime.IsZoneResident(kRoom));
    EXPECT_EQ(Client.Live(kBarrel), 0u) << "the room made a barrel the authority destroyed";
    EXPECT_EQ(Client.Live(kCrate), 1u);
    EXPECT_EQ(AuthoredDeferred, 0u);
}

// The room was loaded for the client's own reasons before it was granted, so its import never saw the
// account; what the account says is put right before the room is acknowledged.
TEST_F(ZoneClientSyncTest, AZoneLoadedBeforeItsGrantIsPutRightBeforeItIsAcknowledged)
{
    Offer({ kHall });
    Settle();
    Authority.Entities().DestroyEntity(Authority.Resolve(kBarrel));
    PushCrateIntoTheHall();
    Settle(4);

    LocalDemand = { kRoom };
    Step();
    ASSERT_TRUE(Client.Runtime.IsZoneResident(kRoom));
    ASSERT_EQ(Client.Live(kBarrel), 1u);

    Offer({ kRoom, kHall });
    Settle();

    EXPECT_EQ(Client.Live(kBarrel), 0u) << "a barrel the authority destroyed stands in the room";
    EXPECT_EQ(Client.Live(kCrate), 1u) << "the room kept its own crate beside the one in the hall";
    EXPECT_TRUE(Client.In(Client.Resolve(kCrate), kHall));
    EXPECT_TRUE(Client.Replication.LastApply().Complete());
}

// A client that never held the room, as a late joiner does not, is given the crate with the hall that holds
// it, and its snapshots still complete.
TEST_F(ZoneClientSyncTest, AClientThatNeverHeldTheOriginIsGivenTheMovedCrate)
{
    PushCrateIntoTheHall();
    Offer({ kHall });
    Settle();

    const EntityId copy = Client.Resolve(kCrate);
    ASSERT_TRUE(Client.In(copy, kHall)) << "the hall arrived without the crate it holds";
    EXPECT_TRUE(Client.In(Client.Resolve(kLid), kHall));
    EXPECT_NEAR(Client.Entities().TryGet<LocalTransform>(copy)->Value.Position.X, 9.0f, 0.01f);
    EXPECT_EQ(MirrorOf(Authority.Resolve(kCrate)), copy);
    EXPECT_EQ(AuthoredDeferred, 0u) << "the crate was named before the client could hold it";

    Offer({ kRoom, kHall });
    Settle();
    EXPECT_EQ(Client.Live(kCrate), 1u) << "the room made the crate the hall holds";
    EXPECT_EQ(KnownToClient(), Authority.Replication.PublishedState().Size())
        << "the client is not up to date with everything it may hold";
    EXPECT_TRUE(Client.Log.Errors().empty()) << Client.Log.Errors().front();
}

// The crate is pushed into the hall from a room this client does not hold, so it has no copy to move; the
// hall's account grows and the client makes it there.
TEST_F(ZoneClientSyncTest, ACrateMovedIntoAHeldZoneFromOneTheClientLacksIsMadeThere)
{
    Offer({ kHall });
    Settle();
    ASSERT_EQ(Client.Live(kCrate), 0u);

    PushCrateIntoTheHall();
    Settle(6);

    const EntityId copy = Client.Resolve(kCrate);
    EXPECT_TRUE(Client.In(copy, kHall)) << "the hall the client holds never gained the crate";
    EXPECT_EQ(MirrorOf(Authority.Resolve(kCrate)), copy);
    EXPECT_TRUE(Client.Replication.LastApply().Complete()) << "the crate is still named before it can be held";
    EXPECT_EQ(KnownToClient(), Authority.Replication.PublishedState().Size() - 1)
        << "everything the client may hold, which is all but the barrel in the room";
}

// The grant went out with the barrel present; it is destroyed before the client acknowledged the room, so no
// record of it ever reached the client and no destroy is owed for it.
TEST_F(ZoneClientSyncTest, AnAuthoredEntityDestroyedBeforeItWasEverSentIsNotKept)
{
    Offer({ kRoom, kHall });
    Step();
    ASSERT_EQ(Client.Replication.LocalZones().StateOf(kRoom), NetZoneScopeState::Acked);
    Authority.Entities().DestroyEntity(Authority.Resolve(kBarrel));
    Settle();

    EXPECT_EQ(Client.Live(kBarrel), 0u) << "the client keeps a barrel the authority destroyed";
    EXPECT_EQ(Client.Live(kCrate), 1u);
}

TEST_F(ZoneClientSyncTest, AWorldSceneEntityDestroyedOnTheAuthorityIsRemovedFromTheClient)
{
    Offer({ kHall });
    Settle();
    ASSERT_EQ(Client.Live(kLamp), 1u);

    Authority.Entities().DestroyEntity(Authority.Resolve(kLamp));
    Settle();

    EXPECT_EQ(Client.Live(kLamp), 0u) << "the client keeps a lamp of the level the authority destroyed";
    EXPECT_EQ(MirrorOf(Authority.Resolve(kStatue)), Client.Resolve(kStatue));
}

// Carried out of a room this client does not hold into the persistent partition, as an attachment to a body
// carries it, so no zone's account names it.
TEST_F(ZoneClientSyncTest, AnAuthoredEntityMovedIntoThePersistentPartitionReachesAClientThatLacksIt)
{
    Offer({ kHall });
    Settle();
    ASSERT_EQ(Client.Live(kCrate), 0u);

    const EntityId crate = Authority.Resolve(kCrate);
    ASSERT_TRUE(Authority.Runtime.MoveEntityToPersistent(crate));
    Settle();

    const EntityId copy = Client.Resolve(kCrate);
    ASSERT_TRUE(Client.Entities().IsAlive(copy)) << "the crate never reached the client";
    EXPECT_EQ(Client.Entities().GetEntityPartition(copy), PersistentStoragePartition);
    EXPECT_EQ(MirrorOf(crate), copy);
    EXPECT_TRUE(Client.Replication.LastApply().Complete()) << "the crate is named before the client can hold it";
}

// The hall's account on the client names what the hall holds now, however often the crate came and went.
TEST_F(ZoneClientSyncTest, AMemberThatLeavesAZoneLeavesTheClientsAccountOfIt)
{
    Offer({ kRoom, kHall });
    Settle();
    for (int trip = 0; trip < 3; ++trip)
    {
        PushCrateIntoTheHall();
        Settle(4);
        ReturnCrateToTheRoom();
        Settle(4);
    }
    PushCrateIntoTheHall();
    Settle(4);

    const ZoneAccount* hall = Client.Store().AccountOf(kHall);
    ASSERT_NE(hall, nullptr);
    const RuntimeZoneRecord* held = Authority.Runtime.FindZone(kHall);
    EXPECT_EQ(hall->Moved.size(), AccountZone(Authority.Entities(), held->StateScope, held->Partition).Moved.size())
        << "the client's account of the hall kept members that left it";
    EXPECT_EQ(Client.Live(kCrate), 1u);
    EXPECT_TRUE(Client.In(Client.Resolve(kCrate), kHall));
}

// An identified entity made in the hall changes the hall's account and no other's, so no other is computed.
TEST_F(ZoneClientSyncTest, AnEntityMadeInOneZoneRecomputesThatZonesAccountAlone)
{
    Offer({ kRoom, kHall });
    Settle();
    World& world = Authority.Entities();
    const auto lantern = [&](std::uint64_t id) {
        const EntityId made = world.CreateEntity(Authority.Runtime.FindZone(kHall)->Partition);
        world.AddComponent<PersistentIdComponent>(made, PersistentIdComponent{ PersistentEntityId{ id } });
    };
    lantern(0x1A27);
    Step();
    lantern(0x1A28);
    Step();

    EXPECT_EQ(Accounts.AccountsComputed, 1u) << "zones nothing changed in were accounted again";
    Step();
    EXPECT_EQ(Accounts.AccountsComputed, 0u);
}

// The hall holds more members another zone authored than one grant carries. What the grant left out is owed,
// and arrives in the following frames with nothing else changing.
TEST_F(ZoneClientSyncTest, MembersAGrantLeftOutArriveWithoutWaitingForAnotherChange)
{
    constexpr std::uint64_t kMembers = 400;
    std::vector<AuthoredEntityState> authored;
    for (std::uint64_t index = 0; index < kMembers; ++index)
        {
        AuthoredEntityState state;
        state.Id = PersistentEntityId{ 0xD000 + index };
        authored.push_back(std::move(state));
    }
    Authority.Store().RecordAuthoredSet(Authority.Store().Scope(kLevel, kGate), std::move(authored));
    World& world = Authority.Entities();
    for (std::uint64_t index = 0; index < kMembers; ++index)
    {
        const EntityId member = world.CreateEntity(Authority.Runtime.FindZone(kHall)->Partition);
        world.AddComponent<PersistentIdComponent>(member, PersistentIdComponent{ PersistentEntityId{ 0xD000 + index } });
        world.AddComponent<LocalTransform>(member, LocalTransform{ Transform3f::Translation(Vec3d{ 9.0, 0.0, 0.0 }) });
    }
    Settle(2);

    Offer({ kHall });
    Step();
    EXPECT_GT(Accounts.MovedLeftOut + Authority.Replication.AccountTotals().MovedDeferred, 0u)
        << "the members all fit one grant, so nothing here is owed";
    Settle(20);

    const ZoneAccount* hall = Client.Store().AccountOf(kHall);
    ASSERT_NE(hall, nullptr);
    EXPECT_EQ(hall->Moved.size(), kMembers) << "members the grant left out never reached the client";
    EXPECT_EQ(Authority.Replication.AccountTotals().MovedRefused, 0u);
}

// A member that cannot be written has nothing to send. It is refused once and counted, never owed, so the
// authority does not send the zone's account again every frame.
TEST_F(ZoneClientSyncTest, AMemberThatCannotBeSentIsRefusedOnceAndNotOwed)
{
    Offer({ kRoom, kHall });
    Settle();
    Authority.Entities().GetResource<ZoneStateSerialization>().Context = nullptr;
    PushCrateIntoTheHall();
    Step();
    EXPECT_EQ(Accounts.MovedRefused, 2u) << "the crate and its lid";

    Step();
    Step();
    EXPECT_EQ(Accounts.BytesQueued, 0u) << "an account the authority can never complete went out again";
    EXPECT_EQ(Authority.Replication.AccountTotals().MovedRefused, 2u);
}

// The room stays loaded here for the client's own reasons while the authority no longer grants it. Granted
// again, what is in it answers to the authority once more.
TEST_F(ZoneClientSyncTest, AZoneRevokedAndGrantedAgainWhileTheClientHoldsItIsFilledAgain)
{
    Offer({ kRoom, kHall });
    Settle();
    LocalDemand = { kRoom };
    Offer({ kHall });
    Settle();
    ASSERT_TRUE(Client.Runtime.IsZoneResident(kRoom));
    ASSERT_EQ(Client.Replication.LocalZones().StateOf(kRoom), NetZoneScopeState::None);

    Offer({ kRoom, kHall });
    Settle();

    EXPECT_TRUE(Client.Replication.LastApply().Complete()) << "the room's entities are named and cannot be held";
    EXPECT_EQ(Client.Live(kBarrel), 1u);
    EXPECT_EQ(MirrorOf(Authority.Resolve(kBarrel)), Client.Resolve(kBarrel));
}

// What stands at its default on the authority is not in the record that fills a room, so each import's own
// copy has to be put there, the second as the first.
TEST_F(ZoneClientSyncTest, ACrateAtItsDefaultIsPutThereEachTimeTheClientImportsItsRoom)
{
    // Forgotten and met again there, so it has never been anywhere else as far as replication knows.
    const EntityId crate = Authority.Resolve(kCrate);
    Authority.Entities().RemoveComponent<NetReplicated>(crate);
    Settle(4);
    Authority.Entities().TryGet<LocalTransform>(crate)->Value = Transform3f{};
    Authority.Entities().AddComponent<NetReplicated>(crate, NetReplicated{});
    EntityId copies[2];
    for (EntityId& copy : copies)
    {
        Offer({ kRoom });
        Settle();
        copy = Client.Resolve(kCrate);
        ASSERT_TRUE(copy.IsValid());
        ASSERT_EQ(MirrorOf(crate), copy);
        EXPECT_NEAR(Client.Entities().TryGet<LocalTransform>(copy)->Value.Position.X, 0.0f, 0.001f);
        Offer({});
        Settle();
        ASSERT_FALSE(Client.Runtime.IsZoneResident(kRoom));
    }
    EXPECT_NE(copies[0], copies[1]) << "the test is about a second import";
}

// While the room is revoked but kept here, the authority destroys the barrel, kills one monster and walks
// another into the hall. Granted again, the room holds only what the authority's room holds.
TEST_F(ZoneClientSyncTest, NothingTheAuthorityDestroyedOrMovedOutWhileAZoneWasRevokedSurvivesItsNextGrant)
{
    Offer({ kRoom, kHall });
    Settle();
    World& world = Authority.Entities();
    const auto monster = [&](Vec3d at) {
        const EntityId made = world.CreateEntity(Authority.Runtime.FindZone(kRoom)->Partition);
        world.AddComponent<NetReplicated>(made, NetReplicated{});
        world.AddComponent<LocalTransform>(made, LocalTransform{ Transform3f::Translation(at) });
        return made;
    };
    const EntityId slain = monster(Vec3d{ 2.0, 0.0, 2.0 });
    const EntityId wanderer = monster(Vec3d{ 2.0, 0.0, -2.0 });
    Settle(4);
    ASSERT_TRUE(Client.In(MirrorOf(slain), kRoom));
    ASSERT_TRUE(Client.In(MirrorOf(wanderer), kRoom));

    LocalDemand = { kRoom };
    Offer({ kHall });
    Settle();
    ASSERT_TRUE(Client.Runtime.IsZoneResident(kRoom));
    world.DestroyEntity(Authority.Resolve(kBarrel));
    world.DestroyEntity(slain);
    world.TryGet<LocalTransform>(wanderer)->Value = Transform3f::Translation(Vec3d{ 9.0, 0.0, -2.0 });
    ASSERT_TRUE(Authority.Runtime.MoveEntityToZone(wanderer, kHall));
    Settle();

    Offer({ kRoom, kHall });
    Settle();

    const auto entitiesIn = [](Machine& machine, ZoneId zone) {
        std::size_t count = 0;
        const StoragePartitionId partition = machine.Runtime.FindZone(zone)->Partition;
        machine.Entities().ForEachComponent<LocalTransform>([&](EntityId entity, const LocalTransform&) {
            count += machine.Entities().GetEntityPartition(entity) == partition ? 1 : 0;
        });
        return count;
    };
    EXPECT_EQ(Client.Live(kBarrel), 0u) << "the room kept a barrel the authority destroyed while it was revoked";
    EXPECT_EQ(entitiesIn(Client, kRoom), entitiesIn(Authority, kRoom))
        << "the room holds entities the authority's room does not";
    EXPECT_EQ(entitiesIn(Client, kHall), entitiesIn(Authority, kHall));
    EXPECT_TRUE(Client.In(MirrorOf(wanderer), kHall));
    EXPECT_EQ(MirrorOf(Authority.Resolve(kCrate)), Client.Resolve(kCrate)) << "the crate was not bound again";
    EXPECT_TRUE(Client.Replication.LastApply().Complete());
}

// The attic is no grant's to gate, so the client says it holds it once it has loaded it, and only then is
// what is in it sent. Until then the client's snapshots go on completing: one naming the bat would wait
// unacknowledged for as long as the attic is not loaded here, and every entity's floor with it.
TEST_F(ZoneClientSyncTest, AnEntityInAZoneTheClientHasNotLoadedYetArrivesOnceItHas)
{
    Offer({ kHall });
    Settle();
    Authority.Import(kAttic);
    World& world = Authority.Entities();
    const EntityId bat = world.CreateEntity(Authority.Runtime.FindZone(kAttic)->Partition);
    world.AddComponent<NetReplicated>(bat, NetReplicated{});
    world.AddComponent<LocalTransform>(bat, LocalTransform{ Transform3f::Translation(Vec3d{ 0.0, 9.0, 0.0 }) });
    Settle(4);
    ASSERT_FALSE(Client.Runtime.IsZoneResident(kAttic));
    EXPECT_FALSE(MirrorOf(bat).IsValid());
    EXPECT_TRUE(Client.Replication.LastApply().Complete()) << "the bat was named before the client could hold it";
    const EntityId bench = Authority.Resolve(PersistentEntityId{ 0xB000 + kHall.Value });
    world.TryGet<LocalTransform>(bench)->Value = Transform3f::Translation(Vec3d{ 13.0, 0.0, 0.0 });
    Settle(4);
    EXPECT_NEAR(Client.Entities().TryGet<LocalTransform>(MirrorOf(bench))->Value.Position.X, 13.0f, 1e-3f)
        << "the client stopped being brought up to date while it lacked the attic";

    LocalDemand = { kAttic };
    Settle(4);

    EXPECT_TRUE(Client.In(MirrorOf(bat), kAttic)) << "the bat never arrived once the attic was loaded";
    EXPECT_TRUE(Client.Replication.LastApply().Complete());
}

TEST_F(ZoneClientSyncTest, AStalkerCrossingReplicates)
{
    Offer({ kRoom, kHall });
    Settle();
    World& world = Authority.Entities();
    const EntityId stalker = world.CreateEntity(Authority.Runtime.FindZone(kRoom)->Partition);
    world.AddComponent<NetReplicated>(stalker, NetReplicated{});
    world.AddComponent<LocalTransform>(stalker, LocalTransform{ Transform3f::Translation(Vec3d{ 7.0, 0.0, 1.0 }) });
    Settle(4);
    ASSERT_TRUE(Client.In(MirrorOf(stalker), kRoom)) << "a stalker spawned in the room was made elsewhere";

    world.TryGet<LocalTransform>(stalker)->Value = Transform3f::Translation(Vec3d{ 8.5, 0.0, 1.0 });
    ASSERT_TRUE(Authority.Runtime.MoveEntityToZone(stalker, kHall));
    Settle(4);

    EXPECT_TRUE(Client.In(MirrorOf(stalker), kHall)) << "the stalker crossed on the authority and not here";
}

// A zone is granted only once the authority holds it, since only then can it account for it.
TEST_F(ZoneClientSyncTest, AZoneIsGrantedOnlyOnceTheAuthorityHoldsIt)
{
    Offer({ kGate, kHall });
    Settle(4);
    EXPECT_EQ(Client.Replication.LocalZones().StateOf(kGate), NetZoneScopeState::None);
    EXPECT_EQ(Client.Replication.LocalZones().StateOf(kHall), NetZoneScopeState::Acked);

    Authority.Import(kGate);
    Settle(4);
    EXPECT_EQ(Client.Replication.LocalZones().StateOf(kGate), NetZoneScopeState::Acked);
}

// What replicated an entity is part of its record, so a remade one goes on replicating.
TEST_F(ZoneClientSyncTest, AMovedCrateRemadeWhenItsZoneReloadsGoesOnReplicatingItsChanges)
{
    Offer({ kRoom, kHall });
    Settle();
    PushCrateIntoTheHall();
    Settle(4);
    Offer({ kRoom });
    Settle();
    ASSERT_FALSE(Client.Runtime.IsZoneResident(kHall));
    Authority.Detach(kHall);
    Authority.Import(kHall);
    const EntityId crate = Authority.Resolve(kCrate);
    ASSERT_TRUE(Authority.In(crate, kHall)) << "the hall did not make the crate it holds";
    Offer({ kRoom, kHall });
    Settle();
    ASSERT_EQ(Client.Live(kCrate), 1u);

    Authority.Entities().TryGet<LocalTransform>(crate)->Value = Transform3f::Translation(Vec3d{ 12.0, 0.0, 3.0 });
    Settle(4);
    const EntityId copy = Client.Resolve(kCrate);
    ASSERT_TRUE(copy.IsValid());
    EXPECT_NEAR(Client.Entities().TryGet<LocalTransform>(copy)->Value.Position.X, 12.0f, 1e-3f)
        << "the remade crate's move never reached the client";
}

namespace
{
    // The room, the hall and the gate in a row, with a dock from the room into the hall.
    WorldPartitionManifest Manor()
    {
        WorldPartitionManifest manifest;
        manifest.Name = "manor";
        manifest.Graphs.push_back(GraphRecord{ .Id = GraphId{ 0x60 }, .Name = "manor" });
        for (const ZoneId zone : kZones)
        {
            const double west = 10.0 * static_cast<double>(zone.Value - kRoom.Value) - 4.0;
            ZoneHeader header;
            header.Id = zone;
            header.Graph = GraphId{ 0x60 };
            header.Name = ZoneIdToString(zone);
            header.SceneRef = "levels/" + header.Name + ".sscene";
            header.CookedSceneRef = { AssetType::Scene, "asset://levels/" + header.Name + ".smap" };
            header.CookedContentHash = zone.Value;
            header.Bounds = Aabb3d(Vec3d{ static_cast<float>(west), 0.0f, -6.0f },
                                   Vec3d{ static_cast<float>(west + 10.0), 4.0f, 6.0f });
            manifest.Zones.push_back(std::move(header));
        }
        manifest.StartZone = kRoom;
        AddFixtureDockPair(manifest, 0x7171, kRoom, kHall, Vec3d{ 6.0, 1.0, 0.0 });
        return manifest;
    }

    // The quarry the barrel remembers is whatever it is handed; the test hands it the player.
    std::optional<EntityId> FirstSubject(const World&, EntityId, std::span<const EntityId> subjects)
    {
        return subjects.empty() ? EntityId{} : subjects.front();
    }

    // A game's rule that keeps every hunter home, whatever the engine's default would choose.
    std::optional<EntityId> NoQuarry(const World&, EntityId, std::span<const EntityId>)
    {
        return EntityId{};
    }
}

// Whether and whom a hunter hunts is the game's to decide: its rule is asked before the engine's default
// (docs/zone/hunting.md, "Starting").
TEST_F(ZoneClientSyncTest, AGamesQuarryRuleReplacesTheEnginesDefaultAndCanKeepAHunterHome)
{
    WorldPartitionRuntime partition([](const ZoneHeader&) { return ZoneLoadRecipe{}; }, WorldPartitionStreamingConfig{});
    std::string error;
    ASSERT_TRUE(partition.LoadManifest(Manor(), &error)) << error;
    World& world = Authority.Entities();
    const EntityId player = world.CreateEntity();
    partition.SetFocus(kPrimaryFocusSource, kHall);
    FollowedFocus followed(world, partition);
    followed.Follow(kPrimaryFocusSource, player);
    EnsureZoneRules(world).HuntQuarry.Register(&FirstSubject, ZoneRuleOwner::Engine);
    EnsureZoneRules(world).HuntQuarry.Register(&NoQuarry);
    ZoneHuntTravel& travel = EnsureZoneHuntTravel(world);

    Offer({ kHall });
    Settle();
    world.AddComponent<ZoneHunt>(Authority.Resolve(kBarrel), ZoneHunt{ 6.0f });
    ASSERT_TRUE(Authority.Runtime.RequestDetach(kRoom));
    Authority.Runtime.FlushLifecycleRequests();
    travel.Start(Authority.Runtime, partition, Authority.Runtime.BeginResidencyProcessing());
    Authority.Runtime.FinalizeResidencyProcessing();

    EXPECT_EQ(travel.Counts().Started, 0u) << "the engine's default chose the quarry over the game's rule";
}

// A hunter that leaves with its zone travels on the authority's clock, arrives in a zone the client holds,
// and is seen by the client as any moved entity is (docs/zone/hunting.md).
TEST_F(ZoneClientSyncTest, AHunterTravellingFromAnUnloadedZoneIsSeenArrivingByTheClientAndThenReplicates)
{
    WorldPartitionRuntime partition([](const ZoneHeader&) { return ZoneLoadRecipe{}; }, WorldPartitionStreamingConfig{});
    std::string error;
    ASSERT_TRUE(partition.LoadManifest(Manor(), &error)) << error;
    World& world = Authority.Entities();
    const EntityId player = world.CreateEntity();
    partition.SetFocus(kPrimaryFocusSource, kHall);
    FollowedFocus followed(world, partition);
    followed.Follow(kPrimaryFocusSource, player);
    EnsureZoneRules(world).HuntQuarry.Register(&FirstSubject);
    ZoneHuntTravel& travel = EnsureZoneHuntTravel(world);
    AuthorityFrame = [&] { travel.Advance(Authority.Runtime, partition, Tick, 1.0 / 60.0); };

    Offer({ kHall });
    Settle();
    const EntityId barrel = Authority.Resolve(kBarrel);
    constexpr float kSpeed = 6.0f;
    world.AddComponent<ZoneHunt>(barrel, ZoneHunt{ kSpeed });
    ASSERT_TRUE(Authority.Runtime.RequestDetach(kRoom));
    Authority.Runtime.FlushLifecycleRequests();
    travel.Start(Authority.Runtime, partition, Authority.Runtime.BeginResidencyProcessing());
    Authority.Runtime.FinalizeResidencyProcessing();
    ASSERT_EQ(travel.Counts().Started, 1u) << "the barrel did not start hunting when the room unloaded";

    const auto travelFrames = static_cast<int>((Vec3d{ 3.0f, 0.0f, 1.0f } - Vec3d{ 6.0f, 1.0f, 0.0f }).Magnitude()
                                               / kSpeed * 60.0f);
    int frames = 0;
    for (; frames < 4 * travelFrames + 20 && Client.Live(kBarrel) == 0; ++frames)
        Step();
    ASSERT_EQ(travel.Counts().Arrived, 1u) << "the barrel never arrived in the hall";
    EXPECT_GE(frames + 1, travelFrames) << "the barrel arrived sooner than its speed allows";
    EXPECT_TRUE(Authority.In(Authority.Resolve(kBarrel), kHall));
    Settle(4);
    EXPECT_EQ(Client.Live(kBarrel), 1u) << "the client did not see the hunter arrive";
    EXPECT_TRUE(Client.In(Client.Resolve(kBarrel), kHall));
    EXPECT_TRUE(Client.Replication.LastApply().Complete()) << "a record the client could not place is still waiting";

    Authority.Entities().TryGet<LocalTransform>(Authority.Resolve(kBarrel))->Value = Transform3f::Translation(Vec3d{ 11.0, 0.0, 2.0 });
    Settle(4);
    EXPECT_NEAR(Client.Entities().TryGet<LocalTransform>(Client.Resolve(kBarrel))->Value.Position.X, 11.0f, 1e-3f)
        << "the hunter's move after it arrived never reached the client";
    EXPECT_TRUE(Authority.Log.Errors().empty());
}
