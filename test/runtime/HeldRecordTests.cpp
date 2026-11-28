#include <ecs/PartitionFollowers.h>
#include <ecs/World.h>
#include <ecs/WorldComponentSchema.h>
#include <net/NetReplicationComponents.h>
#include <world/ComponentRegistrar.h>
#include <world/RuntimeWorld.h>
#include <world/SimulationAuthority.h>
#include <world/held/Held.h>
#include <world/held/HeldRecordIndex.h>
#include <world/held/HeldRecords.h>
#include <world/identity/PersistentEntityIndex.h>
#include <world/identity/PersistentIdComponent.h>

#include <gtest/gtest.h>

#include <cstring>
#include <vector>

namespace
{
    class HeldRecordTest : public ::testing::Test
    {
    protected:
        HeldRecordTest()
        {
            ComponentRegistrar registrar(&Schema, nullptr, nullptr);
            registrar.Add<PersistentIdComponent>();
            registrar.Add<Held>();
            registrar.Add<NetReplicated>();
            registrar.Add<NetRelevanceAnchor>();
            Schema.Seal();
            Schema.Apply(Entities);
            Entities.AddResource<PersistentEntityIndex>();
            Index = &InstallHeldRecords(Entities);
        }

        EntityId Holder(StoragePartitionId partition = StoragePartitionId::Default())
        {
            return Entities.CreateEntity(partition);
        }

        EntityId HeldBy(EntityId holder, std::optional<std::uint16_t> position = {})
        {
            const EntityId record = Entities.CreateEntity();
            HoldRecord(Entities, record, holder, position);
            return record;
        }

        EntityId Authored(StoragePartitionId partition, std::uint64_t id)
        {
            const EntityId entity = Entities.CreateEntity(partition);
            Entities.AddComponent<PersistentIdComponent>(entity, PersistentIdComponent{ PersistentEntityId{ id } });
            return entity;
        }

        PersistentEntityId IdOf(EntityId entity) const { return Entities.TryGet<PersistentIdComponent>(entity)->Id; }

        std::vector<EntityId> RecordsOf(EntityId holder) const
        {
            const std::span<const EntityId> records = Index->RecordsOf(holder);
            return { records.begin(), records.end() };
        }

        WorldComponentSchema Schema;
        World Entities;
        HeldRecordIndex* Index = nullptr;
    };
}

TEST_F(HeldRecordTest, RecordsAreListedByPositionThenByWhenTheyWereHeld)
{
    const EntityId chest = Holder();
    const EntityId second = HeldBy(chest, 2);
    const EntityId first = HeldBy(chest, 0);
    const EntityId alsoSecond = HeldBy(chest, 2);
    const EntityId last = HeldBy(chest);
    const EntityId worlds = HeldBy(EntityId{});

    EXPECT_EQ(RecordsOf(chest), (std::vector{ first, second, alsoSecond, last }));
    EXPECT_EQ(Entities.TryGet<Held>(last)->Position, 3u);
    EXPECT_EQ(RecordsOf(EntityId{}), std::vector{ worlds });
    EXPECT_EQ(Index->HolderOf(second), chest);
    EXPECT_FALSE(Index->HolderOf(worlds).IsValid());
}

TEST_F(HeldRecordTest, AppendingPastTheLastPositionRenumbersTheHolderInItsOrder)
{
    const EntityId chest = Holder();
    const EntityId first = HeldBy(chest, 0);
    const EntityId atLast = HeldBy(chest, 0xFFFF);
    const EntityId past = HeldBy(chest);
    const EntityId further = HeldBy(chest);

    EXPECT_EQ(RecordsOf(chest), (std::vector{ first, atLast, past, further }));
    const std::vector<std::uint16_t> expected{ 0, 1, 2, 3 };
    for (std::size_t i = 0; i < expected.size(); ++i)
        EXPECT_EQ(Entities.TryGet<Held>(RecordsOf(chest)[i])->Position, expected[i]);
    EXPECT_EQ(Index->PositionsExhausted(), 0u);

    HoldRecord(Entities, first, chest);
    EXPECT_EQ(RecordsOf(chest), (std::vector{ atLast, past, further, first }))
        << "the renumbered positions are the ones the index orders by";
}

TEST_F(HeldRecordTest, AHolderWithEveryPositionTakenTiesPastTheLastAndCountsIt)
{
    const EntityId chest = Holder();
    for (std::uint32_t position = 0; position <= 0xFFFF; ++position)
        Entities.AddComponent<Held>(Entities.CreateEntity(),
                                    Held{ .Holder = { .Entity = chest, .Target = {} },
                                          .Position = static_cast<std::uint16_t>(position) });
    const EntityId atLast = RecordsOf(chest).back();

    const EntityId past = HeldBy(chest);

    EXPECT_EQ(Entities.TryGet<Held>(past)->Position, 0xFFFFu);
    EXPECT_EQ(Entities.TryGet<Held>(atLast)->Position, 0xFFFFu);
    EXPECT_EQ(RecordsOf(chest).back(), past);
    EXPECT_EQ(RecordsOf(chest).size(), 0x10001u);
    EXPECT_EQ(Index->PositionsExhausted(), 1u);
}

TEST_F(HeldRecordTest, HoldingARecordGivesItIdentityReplicationAndItsHoldersRelevance)
{
    const EntityId body = Holder(StoragePartitionId{ 3 });
    const EntityId record = HeldBy(body);
    const EntityId worlds = HeldBy(EntityId{});

    ASSERT_NE(Entities.TryGet<PersistentIdComponent>(record), nullptr);
    ASSERT_NE(Entities.TryGet<PersistentIdComponent>(body), nullptr);
    EXPECT_EQ(Entities.TryGet<Held>(record)->Holder.Target, Entities.TryGet<PersistentIdComponent>(body)->Id)
        << "a holder is named by its persistent id, so a save can name it";
    EXPECT_TRUE(Entities.HasComponent<NetReplicated>(record));
    ASSERT_NE(Entities.TryGet<NetRelevanceAnchor>(record), nullptr);
    EXPECT_EQ(Entities.TryGet<NetRelevanceAnchor>(record)->Anchor, body);
    EXPECT_EQ(Entities.GetEntityPartition(record), StoragePartitionId{ 3 });
    EXPECT_EQ(Entities.TryGet<NetRelevanceAnchor>(worlds), nullptr) << "the world's records reach every peer";
    EXPECT_EQ(Entities.GetEntityPartition(worlds), PersistentStoragePartition);
}

TEST_F(HeldRecordTest, ChangingTheHolderMovesTheRecordAndBothRevisions)
{
    const EntityId first = Holder();
    const EntityId second = Holder();
    const EntityId record = HeldBy(first);
    const std::uint32_t firstBefore = Index->Revision(first);
    const std::uint32_t secondBefore = Index->Revision(second);

    HoldRecord(Entities, record, second);

    EXPECT_TRUE(RecordsOf(first).empty());
    EXPECT_EQ(RecordsOf(second), std::vector{ record });
    EXPECT_NE(Index->Revision(first), firstBefore);
    EXPECT_NE(Index->Revision(second), secondBefore);
    EXPECT_EQ(Entities.TryGet<NetRelevanceAnchor>(record)->Anchor, second);

    Entities.DestroyEntity(record);
    EXPECT_TRUE(RecordsOf(second).empty());
    EXPECT_EQ(Index->Count(), 0u);
}

TEST_F(HeldRecordTest, AChangeBeneathANestedHolderMovesEveryRevisionAboveIt)
{
    const EntityId body = Holder();
    const EntityId bag = HeldBy(body);
    const EntityId coin = HeldBy(bag);
    const std::uint32_t bodyBefore = Index->Revision(body);
    const std::uint32_t bagBefore = Index->Revision(bag);

    Index->NoteChanged(coin);

    EXPECT_NE(Index->Revision(bag), bagBefore);
    EXPECT_NE(Index->Revision(body), bodyBefore);
}

TEST_F(HeldRecordTest, AHolderGoingAwayTakesWhatItHeldWhenRecordsSettle)
{
    const EntityId body = Holder();
    const EntityId bag = HeldBy(body);
    const EntityId coin = HeldBy(bag);
    const EntityId worlds = HeldBy(EntityId{});

    Entities.DestroyEntity(body);
    EXPECT_TRUE(Entities.IsAlive(bag)) << "a hook cannot destroy; the records wait for the settle";

    SettleHeldRecords(Entities);

    EXPECT_FALSE(Entities.IsAlive(bag));
    EXPECT_FALSE(Entities.IsAlive(coin)) << "what the held record held goes with it";
    EXPECT_TRUE(Entities.IsAlive(worlds));
    EXPECT_EQ(Index->Count(), 1u);
}

TEST_F(HeldRecordTest, ANewIdentityOnALiveHolderTakesNothing)
{
    const EntityId body = Holder();
    const EntityId record = HeldBy(body);
    const PersistentEntityId before = Entities.TryGet<PersistentIdComponent>(body)->Id;

    (void)Entities.ReplaceComponent<PersistentIdComponent>(
        body, PersistentIdComponent{ PersistentEntityId{ before.Value + 1000 } });
    SettleHeldRecords(Entities);

    EXPECT_TRUE(Entities.IsAlive(record));
    EXPECT_EQ(RecordsOf(body), std::vector{ record });
}

TEST_F(HeldRecordTest, RecordsFollowTheirHolderAcrossPartitions)
{
    const EntityId chest = Holder(StoragePartitionId{ 1 });
    const EntityId bag = HeldBy(chest);
    const EntityId coin = HeldBy(bag);
    (void)DispatchPartitionMoves(Entities);

    (void)Entities.MoveEntityToPartition(chest, StoragePartitionId{ 2 });
    (void)DispatchPartitionMoves(Entities);

    EXPECT_EQ(Entities.GetEntityPartition(bag), StoragePartitionId{ 2 });
    EXPECT_EQ(Entities.GetEntityPartition(coin), StoragePartitionId{ 2 });
}

TEST_F(HeldRecordTest, ARecordWhoseHolderIsNotResidentWaitsForItsIdentity)
{
    constexpr PersistentEntityId kBody{ 0x4242 };
    const EntityId record = Entities.CreateEntity();
    Entities.AddComponent<Held>(record, Held{ .Holder = { .Entity = {}, .Target = kBody }, .Position = 0 });
    SettleHeldRecords(Entities);

    EXPECT_EQ(Index->AwaitedHolderOf(record), kBody);
    EXPECT_TRUE(RecordsOf(EntityId{}).empty()) << "waiting is not the world";
    ASSERT_NE(Entities.TryGet<NetRelevanceAnchor>(record), nullptr);
    EXPECT_FALSE(Entities.TryGet<NetRelevanceAnchor>(record)->Anchor.IsValid()) << "it reaches nobody while it waits";

    const EntityId body = Holder();
    Entities.AddComponent<PersistentIdComponent>(body, PersistentIdComponent{ kBody });
    SettleHeldRecords(Entities);

    EXPECT_EQ(RecordsOf(body), std::vector{ record });
    EXPECT_EQ(Entities.TryGet<NetRelevanceAnchor>(record)->Anchor, body);
}

TEST_F(HeldRecordTest, AnOverwriteFromTheWireRunsTheHooks)
{
    const EntityId first = Holder();
    const EntityId second = Holder();
    const EntityId record = HeldBy(first);
    Held moved = *Entities.TryGet<Held>(record);
    moved.Holder = PersistableRef{ .Entity = second, .Target = {} };
    std::byte bytes[sizeof(Held)];
    std::memcpy(bytes, &moved, sizeof(Held));

    ASSERT_TRUE(Schema.SetComponentBytes(Entities, record, ResolveComponentTypeId<Held>(), bytes));

    EXPECT_TRUE(RecordsOf(first).empty());
    EXPECT_EQ(RecordsOf(second), std::vector{ record });
}

TEST_F(HeldRecordTest, DestroyingEveryRecordLeavesTheIndexEmpty)
{
    const EntityId body = Holder();
    (void)HeldBy(HeldBy(body));
    (void)HeldBy(EntityId{});
    const EntityId waiting = Entities.CreateEntity();
    Entities.AddComponent<Held>(waiting, Held{ .Holder = { .Entity = {}, .Target = PersistentEntityId{ 9 } } });

    DestroyHeldRecords(Entities);

    EXPECT_EQ(Index->Count(), 0u);
    EXPECT_FALSE(Entities.IsAlive(waiting));
    EXPECT_TRUE(Entities.IsAlive(body));
}

TEST_F(HeldRecordTest, AnAuthoredRecordThatChangesHolderTakesARuntimeIdAndSoDoesWhatItHolds)
{
    const EntityId chest = Holder();
    const EntityId thief = Holder();
    const EntityId purse = Entities.CreateEntity();
    Entities.AddComponent<PersistentIdComponent>(purse, PersistentIdComponent{ PersistentEntityId{ 0x9E5E } });
    HoldRecord(Entities, purse, chest);
    const EntityId coin = Entities.CreateEntity();
    Entities.AddComponent<PersistentIdComponent>(coin, PersistentIdComponent{ PersistentEntityId{ 0xC014 } });
    HoldRecord(Entities, coin, purse);

    HoldRecord(Entities, purse, chest, std::uint16_t{ 4 });
    EXPECT_EQ(Entities.TryGet<PersistentIdComponent>(purse)->Id, PersistentEntityId{ 0x9E5E })
        << "a new place under the same holder is not a new holder";

    HoldRecord(Entities, purse, thief);

    const PersistentEntityId purseId = Entities.TryGet<PersistentIdComponent>(purse)->Id;
    EXPECT_FALSE(IsAuthoredPersistentEntityId(purseId));
    EXPECT_FALSE(IsAuthoredPersistentEntityId(Entities.TryGet<PersistentIdComponent>(coin)->Id));
    EXPECT_EQ(Entities.TryGet<Held>(coin)->Holder.Target, purseId);
    EXPECT_FALSE(Entities.GetResource<PersistentEntityIndex>().TryResolve(PersistentEntityId{ 0x9E5E }).IsValid());
    EXPECT_EQ(RecordsOf(purse), std::vector{ coin });
}

TEST_F(HeldRecordTest, AChangeToAnAuthoredRecordKeepsItsAuthoredId)
{
    const StoragePartitionId zone{ 3 };
    const EntityId chest = Authored(zone, 0xC4E5);
    const EntityId stack = Authored(zone, 0xA770);
    HoldRecord(Entities, stack, chest);
    const std::uint32_t before = Index->Revision(chest);

    NoteHeldRecordChanged(Entities, stack);

    EXPECT_EQ(IdOf(stack), PersistentEntityId{ 0xA770 }) << "its zone patches a change; only leaving the zone re-mints";
    EXPECT_NE(Index->Revision(chest), before);
    EXPECT_EQ(RecordsOf(chest), std::vector{ stack });
}

TEST_F(HeldRecordTest, AnAuthoredRecordMovedToAnotherAuthoredHolderOfItsZoneKeepsItsIdAndSoDoesWhatItHolds)
{
    const StoragePartitionId zone{ 3 };
    const EntityId chest = Authored(zone, 0xC4E5);
    const EntityId shelf = Authored(zone, 0x5E1F);
    const EntityId purse = Authored(zone, 0x9E5E);
    HoldRecord(Entities, purse, chest);
    const EntityId coin = Authored(zone, 0xC014);
    HoldRecord(Entities, coin, purse);

    HoldRecord(Entities, purse, shelf);

    EXPECT_EQ(IdOf(purse), PersistentEntityId{ 0x9E5E });
    EXPECT_EQ(IdOf(coin), PersistentEntityId{ 0xC014 });
    EXPECT_EQ(Entities.TryGet<Held>(purse)->Holder.Target, PersistentEntityId{ 0x5E1F });
    EXPECT_EQ(RecordsOf(shelf), std::vector{ purse });
    EXPECT_TRUE(RecordsOf(chest).empty());
    EXPECT_EQ(Entities.GetResource<PersistentEntityIndex>().TryResolve(PersistentEntityId{ 0x9E5E }), purse);
}

TEST_F(HeldRecordTest, AnAuthoredRecordTakesARuntimeIdWhenWhatTakesItIsNotAnAuthoredHolderOfItsZone)
{
    const StoragePartitionId zone{ 3 };
    struct Case
    {
        const char* Name;
        EntityId Taker;
    };
    const Case cases[] = {
        { "an authored holder of another zone", Authored(StoragePartitionId{ 4 }, 0x0715) },
        { "a run-time holder of its own zone", Holder(zone) },
        { "the world", EntityId{} },
    };
    std::uint64_t next = 0x100;
    for (const Case& c : cases)
    {
        const EntityId chest = Authored(zone, ++next);
        const EntityId stack = Authored(zone, ++next);
        HoldRecord(Entities, stack, chest);

        HoldRecord(Entities, stack, c.Taker);

        EXPECT_FALSE(IsAuthoredPersistentEntityId(IdOf(stack))) << c.Name;
        EXPECT_FALSE(Entities.GetResource<PersistentEntityIndex>().TryResolve(PersistentEntityId{ next }).IsValid())
            << c.Name;
    }
}

TEST_F(HeldRecordTest, DestroyingTheRecordsLeavesWhatContentAuthored)
{
    const EntityId chest = Holder();
    const EntityId authored = Entities.CreateEntity();
    Entities.AddComponent<PersistentIdComponent>(authored, PersistentIdComponent{ PersistentEntityId{ 0x5A0D } });
    Entities.AddComponent<Held>(authored, Held{ .Holder = { .Entity = chest, .Target = {} } });
    const EntityId made = HeldBy(chest);

    DestroyHeldRecords(Entities);

    EXPECT_TRUE(Entities.IsAlive(authored));
    EXPECT_FALSE(Entities.IsAlive(made));
}

TEST_F(HeldRecordTest, ALevelsWaitingRecordsAreSetAsideResumedAndDestroyedAlone)
{
    const EntityId body = Holder();
    const EntityId held = HeldBy(body);
    const PersistentEntityId chest{ 0xC4E57 };
    const ZoneStateScope cellar{ .Level = ZoneStateLevelId{ 1 }, .Zone = ZoneId{ 0x51 } };
    const ZoneStateScope copy{ .Level = ZoneStateLevelId{ 2 }, .Zone = ZoneId{ 0x51 } };
    const auto waitingIn = [&](ZoneStateScope scope) {
        const EntityId record = Entities.CreateEntity();
        Entities.AddComponent<Held>(record, Held{ .Holder = { .Entity = {}, .Target = chest } });
        Index->Await(record, chest, scope);
        return record;
    };
    const EntityId inCellar = waitingIn(cellar);
    const EntityId inCopy = waitingIn(copy);

    SetAsideHeldRecords(Entities, cellar.Level);
    EXPECT_EQ(Index->AwaitingRecords(), std::vector{ inCopy }) << "set aside, it is in no lookup";
    EXPECT_EQ(Index->SetAsideRecords(cellar.Level), std::vector{ inCellar });
    const EntityId arrived = Entities.CreateEntity();
    Entities.AddComponent<PersistentIdComponent>(arrived, PersistentIdComponent{ chest });
    EXPECT_EQ(RecordsOf(arrived), std::vector{ inCopy }) << "the other level's record does not find this holder";
    Entities.DestroyEntity(arrived);
    SettleHeldRecords(Entities);

    ResumeHeldRecords(Entities, cellar.Level);
    EXPECT_EQ(Index->AwaitedHolderOf(inCellar), chest);
    EXPECT_TRUE(Index->SetAsideRecords(cellar.Level).empty());

    SetAsideHeldRecords(Entities, cellar.Level);
    DestroySetAsideHeldRecords(Entities, cellar.Level);
    EXPECT_FALSE(Entities.IsAlive(inCellar));
    EXPECT_TRUE(Entities.IsAlive(held));
}

TEST_F(HeldRecordTest, AHolderWhoseRecordsAreAllGoneKeepsNoRevision)
{
    const EntityId body = Holder();
    (void)HeldBy(HeldBy(body));
    Entities.DestroyEntity(body);
    DestroyHeldRecords(Entities);
    EXPECT_EQ(Index->Revision(body), 0u);

    Entities.AddResource<SimulationAuthority>().Authoritative = false;
    const EntityId peer = Holder();
    const EntityId record = Entities.CreateEntity();
    Entities.AddComponent<Held>(record, Held{ .Holder = { .Entity = peer, .Target = {} } });
    ASSERT_NE(Index->Revision(peer), 0u);
    Entities.DestroyEntity(record);
    Entities.DestroyEntity(peer);
    SettleHeldRecords(Entities);
    EXPECT_EQ(Index->Revision(peer), 0u);
}

TEST_F(HeldRecordTest, RecordsWaitingForOneHolderAreGivenInTheOrderTheyWereListed)
{
    const EntityId earlier = Entities.CreateEntity();
    const EntityId later = Entities.CreateEntity();
    const EntityId other = Entities.CreateEntity();
    Entities.AddComponent<Held>(later, Held{ .Holder = { .Entity = {}, .Target = PersistentEntityId{ 9 } } });
    Entities.AddComponent<Held>(earlier, Held{ .Holder = { .Entity = {}, .Target = PersistentEntityId{ 9 } } });
    Entities.AddComponent<Held>(other, Held{ .Holder = { .Entity = {}, .Target = PersistentEntityId{ 4 } } });

    EXPECT_EQ(Index->AwaitingRecords(), (std::vector{ other, later, earlier }));
}

TEST_F(HeldRecordTest, APlacedRecordIsSettledAsAHeldOneIs)
{
    const EntityId body = Holder(StoragePartitionId{ 3 });
    (void)HeldBy(body, 0xFFFF);
    const EntityId placed = PlaceHeldRecord(Entities, body, ArchetypeSignature{});
    const EntityId worlds = PlaceHeldRecord(Entities, EntityId{}, ArchetypeSignature{}, std::uint16_t{ 7 });

    ASSERT_TRUE(placed.IsValid());
    EXPECT_EQ(RecordsOf(body).back(), placed);
    EXPECT_EQ(Entities.TryGet<Held>(placed)->Position, 1u) << "placing appends as holding does, renumbering first";
    EXPECT_EQ(Entities.TryGet<Held>(placed)->Holder.Target, Entities.TryGet<PersistentIdComponent>(body)->Id);
    ASSERT_NE(Entities.TryGet<PersistentIdComponent>(placed), nullptr);
    EXPECT_FALSE(IsAuthoredPersistentEntityId(Entities.TryGet<PersistentIdComponent>(placed)->Id));
    EXPECT_TRUE(Entities.HasComponent<NetReplicated>(placed));
    EXPECT_EQ(Entities.TryGet<NetRelevanceAnchor>(placed)->Anchor, body);
    EXPECT_EQ(Entities.GetEntityPartition(placed), StoragePartitionId{ 3 });
    EXPECT_EQ(RecordsOf(EntityId{}), std::vector{ worlds });
    EXPECT_EQ(Entities.TryGet<Held>(worlds)->Position, 7u);
    EXPECT_EQ(Entities.TryGet<NetRelevanceAnchor>(worlds), nullptr);
    EXPECT_EQ(Entities.GetEntityPartition(worlds), PersistentStoragePartition);

    Entities.AddResource<SimulationAuthority>().Authoritative = false;
    EXPECT_FALSE(PlaceHeldRecord(Entities, body, ArchetypeSignature{}).IsValid());
}
