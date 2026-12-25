// The first consumer of persistent entity identity: a zone that streams out
// and back must not resurrect entities the simulation destroyed. The store's
// diff mechanics are covered directly, then the full path — import, destroy,
// detach-capture, re-import suppression — through RuntimeWorld and the real
// package importer. RestreamedZoneMatchesAFreshAttach pins the complement: a
// zone with no recorded deviation restreams verbatim.

#include "CapturedLog.h"

#include <core/logging/LoggingProvider.h>
#include <ecs/WorldComponentSchema.h>
#include <world/RuntimeWorld.h>
#include <world/identity/PersistentEntityIndex.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/build/EntityBuildPackage.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <world/serialization/SceneSerializationContext.h>
#include <world/transform/TransformComponents.h>
#include <zone/ZonePackageImporter.h>
#include <zone/ZoneStateLifetime.h>
#include <zone/ZoneStateLists.h>
#include <zone/ZoneStateStore.h>

#include "SceneSpawnHarness.h"

#include <world/SimulationAuthority.h>

#include <gtest/gtest.h>

#include <array>
#include <algorithm>
#include <cstdint>
#include <optional>
#include <initializer_list>
#include <span>
#include <string>
#include <vector>

namespace
{
WorldComponentSchema IdentityOnlySchema()
{
    WorldComponentSchema schema;
    schema.Add<PersistentIdComponent>();
    schema.Seal();
    return schema;
}

ZoneParticipation LogicOnly()
{
    ZoneParticipation participation;
    participation.Logic = true;
    return participation;
}

void FinishResidency(RuntimeWorld& runtime)
{
    (void)runtime.BeginResidencyProcessing();
    runtime.FinalizeResidencyProcessing();
}

EntityBuildPackage MakeIdentifiedPackage(std::span<const PersistentEntityId> ids)
{
    EntityBuildPackage package;
    for (const PersistentEntityId id : ids)
    {
        const PackageEntityId local = package.CreateEntity();
        EXPECT_TRUE(package.AddComponent<PersistentIdComponent>(local, { id }));
        EXPECT_TRUE(package.SetPersistentId(local, id));
    }
    return package;
}

std::size_t AliveCount(const World& world)
{
    return world.GetAliveEntities().size();
}

const LevelReference kGarden{ .Kind = LevelKind::World, .Name = "garden" };

ZoneStateScope ScopeOf(ZoneStateStore& store, ZoneId zone)
{
    return store.Scope(kGarden, zone);
}

ZoneStateScope ScopeOf(RuntimeWorld& runtime, ZoneId zone)
{
    return ScopeOf(runtime.Entities().GetResource<ZoneStateStore>(), zone);
}

std::vector<PersistentEntityId> DestroyedIn(const DurableZoneState& zone)
{
    const std::optional<std::vector<ZoneStateList>> lists = DecodeZoneLists(*zone.Lists);
    for (const ZoneStateList& list : lists.value_or(std::vector<ZoneStateList>{}))
        if (list.Name == kDestroyedZoneList)
            return DecodeIdList(list.Payload).value_or(std::vector<PersistentEntityId>{});
    return {};
}

std::vector<AuthoredEntityState> Authored(std::initializer_list<std::uint64_t> ids,
                                          ZoneStateForgetting forgotten = ZoneStateForgetting::Never)
{
    std::vector<AuthoredEntityState> authored;
    for (const std::uint64_t id : ids)
        authored.push_back(AuthoredEntityState{ PersistentEntityId{ id }, forgotten, {}, {} });
    return authored;
}
} // namespace

TEST(ZoneStateStore, CaptureDiffsAuthoredAgainstLive)
{
    ZoneStateStore store;
    const std::vector authored = Authored({ 0xa, 0xb, 0xc });
    store.RecordAuthoredSet(ScopeOf(store, ZoneId{ 1 }), authored);

    const std::array live{ PersistentEntityId{ 0xb }, PersistentEntityId{ 0xc } };
    store.RecordCapture(ScopeOf(store, ZoneId{ 1 }), live, ZoneCapture::Detach);

    EXPECT_TRUE(store.IsRecordedDestroyed(ScopeOf(store, ZoneId{ 1 }), PersistentEntityId{ 0xa }));
    EXPECT_FALSE(store.IsRecordedDestroyed(ScopeOf(store, ZoneId{ 1 }), PersistentEntityId{ 0xb }));
    EXPECT_EQ(store.RecordedDestroyedCount(ScopeOf(store, ZoneId{ 1 })), 1u);
    EXPECT_FALSE(store.IsRecordedDestroyed(ScopeOf(store, ZoneId{ 2 }), PersistentEntityId{ 0xa }));
}

TEST(ZoneStateStore, TheSameZoneOfTwoLevelsIsTwoRecords)
{
    ZoneStateStore store;
    const ZoneStateScope map = store.Scope(LevelReference{ .Kind = LevelKind::Scene, .Name = "levels/hall" }, kSceneLevelZone);
    const ZoneStateScope world = store.Scope(LevelReference{ .Kind = LevelKind::World, .Name = "hall" }, kSceneLevelZone);
    EXPECT_NE(map, world);
    EXPECT_EQ(store.Scope(LevelReference{ .Kind = LevelKind::Scene, .Name = "levels/hall" }, kSceneLevelZone), map);

    store.RecordAuthoredSet(map, Authored({ 0xa }));
    store.RecordAuthoredSet(world, Authored({ 0xa }));
    store.RecordCapture(map, {}, ZoneCapture::Detach);

    EXPECT_TRUE(store.IsRecordedDestroyed(map, PersistentEntityId{ 0xa }));
    EXPECT_FALSE(store.IsRecordedDestroyed(world, PersistentEntityId{ 0xa }));
}

TEST(ZoneStateStore, WhatALevelRecordsDestroyedIsReadOverItsZonesAwayOrNot)
{
    ZoneStateStore store;
    const ZoneStateScope away = ScopeOf(store, ZoneId{ 1 });
    const ZoneStateScope resident = ScopeOf(store, ZoneId{ 2 });
    store.RecordAuthoredSet(away, Authored({ 0xa }));
    store.RecordCapture(away, {}, ZoneCapture::Detach);
    store.RecordAuthoredSet(resident, Authored({ 0xb, 0xc }));
    const std::array live{ PersistentEntityId{ 0xc } };
    store.RecordCapture(resident, live, ZoneCapture::Live);
    const ZoneStateScope elsewhere =
        store.Scope(LevelReference{ .Kind = LevelKind::Scene, .Name = "elsewhere" }, ZoneId{ 1 });
    store.RecordAuthoredSet(elsewhere, Authored({ 0xd }));
    store.RecordCapture(elsewhere, {}, ZoneCapture::Detach);

    std::vector<PersistentEntityId> destroyed = store.RecordedDestroyedIn(*store.LevelOf(away.Level));
    std::ranges::sort(destroyed, {}, &PersistentEntityId::Value);
    EXPECT_EQ(destroyed, (std::vector{ PersistentEntityId{ 0xa }, PersistentEntityId{ 0xb } }));
}

TEST(ZoneStateStore, CaptureAccumulatesAcrossResidencies)
{
    ZoneStateStore store;
    const std::vector authored = Authored({ 0xa, 0xb, 0xc });

    // First residency destroys A. The re-import records the same authored set
    // (a property of the cooked artifact) and its live set lacks both the
    // suppressed A and the newly destroyed B.
    store.RecordAuthoredSet(ScopeOf(store, ZoneId{ 1 }), authored);
    const std::array firstLive{ PersistentEntityId{ 0xb }, PersistentEntityId{ 0xc } };
    store.RecordCapture(ScopeOf(store, ZoneId{ 1 }), firstLive, ZoneCapture::Detach);

    store.RecordAuthoredSet(ScopeOf(store, ZoneId{ 1 }), authored);
    const std::array secondLive{ PersistentEntityId{ 0xc } };
    store.RecordCapture(ScopeOf(store, ZoneId{ 1 }), secondLive, ZoneCapture::Detach);

    EXPECT_TRUE(store.IsRecordedDestroyed(ScopeOf(store, ZoneId{ 1 }), PersistentEntityId{ 0xa }));
    EXPECT_TRUE(store.IsRecordedDestroyed(ScopeOf(store, ZoneId{ 1 }), PersistentEntityId{ 0xb }));
    EXPECT_EQ(store.RecordedDestroyedCount(ScopeOf(store, ZoneId{ 1 })), 2u);
}

TEST(ZoneStateStore, CaptureWithoutAuthoredRecordIsIgnored)
{
    ZoneStateStore store;
    const std::array live{ PersistentEntityId{ 0xb } };
    store.RecordCapture(ScopeOf(store, ZoneId{ 7 }), live, ZoneCapture::Detach);
    EXPECT_EQ(store.RecordedDestroyedCount(ScopeOf(store, ZoneId{ 7 })), 0u);
}

TEST(ZoneStateStore, RepeatedCaptureWithoutReimportKeepsTheDeviation)
{
    ZoneStateStore store;
    const std::vector authored = Authored({ 0xa, 0xb });
    store.RecordAuthoredSet(ScopeOf(store, ZoneId{ 1 }), authored);
    const std::array live{ PersistentEntityId{ 0xb } };
    store.RecordCapture(ScopeOf(store, ZoneId{ 1 }), live, ZoneCapture::Detach);
    ASSERT_TRUE(store.IsRecordedDestroyed(ScopeOf(store, ZoneId{ 1 }), PersistentEntityId{ 0xa }));

    // Only an import supplies a baseline, so a capture without one has nothing
    // to diff. Recomputing from an empty baseline would read as "everything
    // survived" and quietly resurrect A.
    store.RecordCapture(ScopeOf(store, ZoneId{ 1 }), {}, ZoneCapture::Detach);

    EXPECT_TRUE(store.IsRecordedDestroyed(ScopeOf(store, ZoneId{ 1 }), PersistentEntityId{ 0xa }));
    EXPECT_EQ(store.RecordedDestroyedCount(ScopeOf(store, ZoneId{ 1 })), 1u);
}

TEST(ZoneStateStore, ClearRestoresAuthoredReplay)
{
    ZoneStateStore store;
    const std::vector authored = Authored({ 0xa });
    store.RecordAuthoredSet(ScopeOf(store, ZoneId{ 1 }), authored);
    store.RecordCapture(ScopeOf(store, ZoneId{ 1 }), {}, ZoneCapture::Detach);
    ASSERT_TRUE(store.IsRecordedDestroyed(ScopeOf(store, ZoneId{ 1 }), PersistentEntityId{ 0xa }));

    store.Clear();
    EXPECT_FALSE(store.IsRecordedDestroyed(ScopeOf(store, ZoneId{ 1 }), PersistentEntityId{ 0xa }));
}

TEST(ZoneStateStore, WhatIsForgottenAtDetachIsNotRecordedWhenTheZoneLeaves)
{
    ZoneStateStore store;
    store.RecordAuthoredSet(ScopeOf(store, ZoneId{ 1 }), Authored({ 0xa }, ZoneStateForgetting::AtDetach));
    store.RecordCapture(ScopeOf(store, ZoneId{ 1 }), {}, ZoneCapture::Live);
    EXPECT_TRUE(store.IsRecordedDestroyed(ScopeOf(store, ZoneId{ 1 }), PersistentEntityId{ 0xa })) << "gone while the zone stays";

    store.RecordCapture(ScopeOf(store, ZoneId{ 1 }), {}, ZoneCapture::Detach);
    EXPECT_FALSE(store.IsRecordedDestroyed(ScopeOf(store, ZoneId{ 1 }), PersistentEntityId{ 0xa }));
}

TEST(ZoneStateStore, ALiveCaptureKeepsTheAuthoredSetForTheNext)
{
    ZoneStateStore store;
    store.RecordAuthoredSet(ScopeOf(store, ZoneId{ 1 }), Authored({ 0xa, 0xb }));
    const std::array first{ PersistentEntityId{ 0xa }, PersistentEntityId{ 0xb } };
    store.RecordCapture(ScopeOf(store, ZoneId{ 1 }), first, ZoneCapture::Live);
    const std::array second{ PersistentEntityId{ 0xb } };
    store.RecordCapture(ScopeOf(store, ZoneId{ 1 }), second, ZoneCapture::Live);
    EXPECT_TRUE(store.IsRecordedDestroyed(ScopeOf(store, ZoneId{ 1 }), PersistentEntityId{ 0xa }));
}

TEST(ZoneStateStore, OnlyWhatIsNeverForgottenIsDurableAndItExportsInIdOrder)
{
    ZoneStateStore store;
    std::vector authored = Authored({ 0x30, 0x10, 0x20 });
    authored.push_back(AuthoredEntityState{ PersistentEntityId{ 0x40 }, ZoneStateForgetting::AtRestore, {}, {} });
    store.RecordAuthoredSet(ScopeOf(store, ZoneId{ 9 }), authored);
    store.RecordAuthoredSet(ScopeOf(store, ZoneId{ 3 }), Authored({ 0x50 }));
    store.RecordCapture(ScopeOf(store, ZoneId{ 9 }), std::array{ PersistentEntityId{ 0x20 } }, ZoneCapture::Live);
    store.RecordCapture(ScopeOf(store, ZoneId{ 3 }), {}, ZoneCapture::Live);

    const std::vector<DurableLevelState> durable = store.ExportDurable();
    ASSERT_EQ(durable.size(), 1u);
    ASSERT_EQ(durable[0].Zones.size(), 2u);
    EXPECT_EQ(durable[0].Level, kGarden);
    EXPECT_EQ(durable[0].Zones[0].Zone, ZoneId{ 3 });
    EXPECT_EQ(durable[0].Zones[1].Zone, ZoneId{ 9 });
    EXPECT_EQ(DestroyedIn(durable[0].Zones[1]), (std::vector{ PersistentEntityId{ 0x10 }, PersistentEntityId{ 0x30 } }))
        << "0x40 is forgotten at restore and 0x20 lives";

    ZoneStateStore restored;
    restored.RecordAuthoredSet(ScopeOf(restored, ZoneId{ 5 }), Authored({ 0x60 }));
    restored.RecordCapture(ScopeOf(restored, ZoneId{ 5 }), {}, ZoneCapture::Detach);
    restored.Install(durable);
    const std::vector<DurableLevelState> again = restored.ExportDurable();
    ASSERT_EQ(again.size(), 1u);
    ASSERT_EQ(again[0].Zones.size(), 2u);
    EXPECT_EQ(again[0].Zones[1].Lists, durable[0].Zones[1].Lists) << "an untouched zone is the blob it was installed as";
    EXPECT_FALSE(restored.IsRecordedDestroyed(ScopeOf(restored, ZoneId{ 5 }), PersistentEntityId{ 0x60 })) << "install replaces";
    EXPECT_TRUE(restored.IsRecordedDestroyed(ScopeOf(restored, ZoneId{ 9 }), PersistentEntityId{ 0x10 }));
}

TEST(ZoneStateStore, AnUnchangedResidentZoneIsTheSameBlobInTwoExports)
{
    ZoneStateStore store;
    const ZoneStateScope scope = ScopeOf(store, ZoneId{ 9 });
    store.RecordAuthoredSet(scope, Authored({ 0x10, 0x20 }));
    store.RecordCapture(scope, std::array{ PersistentEntityId{ 0x20 } }, ZoneCapture::Live);
    const EncodedZoneLists first = store.ExportDurable()[0].Zones[0].Lists;
    store.RecordCapture(scope, std::array{ PersistentEntityId{ 0x20 } }, ZoneCapture::Live);
    EXPECT_EQ(store.ExportDurable()[0].Zones[0].Lists, first);
    store.RecordCapture(scope, {}, ZoneCapture::Live);
    EXPECT_NE(store.ExportDurable()[0].Zones[0].Lists, first) << "a change makes a new blob";
}

TEST(ZoneStateStore, ForgettingALevelLeavesTheOthers)
{
    ZoneStateStore store;
    const ZoneStateScope garden = ScopeOf(store, ZoneId{ 9 });
    const ZoneStateScope cellar = store.Scope(LevelReference{ .Kind = LevelKind::Scene, .Name = "levels/cellar" }, kSceneLevelZone);
    for (const ZoneStateScope scope : { garden, cellar })
    {
        store.RecordAuthoredSet(scope, Authored({ 0x10 }));
        store.RecordCapture(scope, {}, ZoneCapture::Detach);
    }
    store.ForgetLevel(kGarden);
    EXPECT_FALSE(store.IsRecordedDestroyed(garden, PersistentEntityId{ 0x10 }));
    EXPECT_TRUE(store.IsRecordedDestroyed(cellar, PersistentEntityId{ 0x10 }));
}

TEST(ZoneStateStore, ACaptureDropsPatchesOfEntitiesTheZoneNoLongerHas)
{
    ZoneStateStore store;
    const ZoneStateScope scope = ScopeOf(store, ZoneId{ 4 });
    store.RecordAuthoredSet(scope, Authored({ 0x10, 0x20 }));
    const PersistentEntityId runtime{ PersistentEntityIdRuntimeBit | 7 };
    const JsonValue patch(JsonValue::Object{ { "Attributes", JsonValue(JsonValue::Object{}) } });
    store.RecordPatch(scope, PersistentEntityId{ 0x10 }, patch);
    store.RecordPatch(scope, PersistentEntityId{ 0x20 }, patch);
    store.RecordPatch(scope, runtime, patch);

    store.RecordCapture(scope, std::array{ PersistentEntityId{ 0x10 }, runtime }, ZoneCapture::Live);

    EXPECT_NE(store.PatchOf(scope, PersistentEntityId{ 0x10 }), nullptr);
    EXPECT_EQ(store.PatchOf(scope, PersistentEntityId{ 0x20 }), nullptr) << "destroyed, so nothing to patch";
    EXPECT_EQ(store.PatchOf(scope, runtime), nullptr) << "not the zone's";
}

TEST(ZoneStateStore, AnEmptyPatchForgetsTheEntitys)
{
    ZoneStateStore store;
    const ZoneStateScope scope = ScopeOf(store, ZoneId{ 4 });
    store.RecordAuthoredSet(scope, Authored({ 0x10 }));
    store.RecordPatch(scope, PersistentEntityId{ 0x10 },
                      JsonValue(JsonValue::Object{ { "Attributes", JsonValue(JsonValue::Object{}) } }));
    store.RecordPatch(scope, PersistentEntityId{ 0x10 }, JsonValue(JsonValue::Object{}));
    EXPECT_EQ(store.PatchOf(scope, PersistentEntityId{ 0x10 }), nullptr);
}

TEST(ZoneStateMemory, AChildTakesItsParentsLifetimeAndIsForgottenAtRestore)
{
    WorldComponentSchema schema;
    schema.Add<PersistentIdComponent>();
    schema.Add<LocalTransform>();
    schema.Add<WorldTransform>();
    schema.Add<Parent>();
    schema.Add<ZoneStateLifetime>();
    schema.Seal();
    RuntimeWorld runtime(schema);

    const ZoneId zone{ 44 };
    const PersistentEntityId enemy{ 0x500 };
    const PersistentEntityId weapon{ 0x501 };
    const PersistentEntityId gate{ 0x600 };
    const auto package = [&] {
        EntityBuildPackage built;
        const PackageEntityId root = built.CreateEntity();
        EXPECT_TRUE(built.AddComponent<PersistentIdComponent>(root, { enemy }));
        EXPECT_TRUE(built.SetPersistentId(root, enemy));
        EXPECT_TRUE(built.AddComponent<ZoneStateLifetime>(root, { ZoneStateForgetting::AtRestore }));
        const PackageEntityId child = built.CreateEntity();
        EXPECT_TRUE(built.AddComponent<PersistentIdComponent>(child, { weapon }));
        EXPECT_TRUE(built.SetPersistentId(child, weapon));
        EXPECT_TRUE(built.SetParent(child, root));
        const PackageEntityId kept = built.CreateEntity();
        EXPECT_TRUE(built.AddComponent<PersistentIdComponent>(kept, { gate }));
        EXPECT_TRUE(built.SetPersistentId(kept, gate));
        return built;
    };

    ZoneImportError error;
    ASSERT_TRUE(ImportZonePackage(runtime, schema, zone, package(), LogicOnly(), &error, ScopeOf(runtime, zone))) << error.Message;
    FinishResidency(runtime);
    auto* index = runtime.Entities().TryGetResource<PersistentEntityIndex>();
    runtime.Entities().DestroyEntity(index->TryResolve(weapon));
    runtime.Entities().DestroyEntity(index->TryResolve(enemy));
    runtime.Entities().DestroyEntity(index->TryResolve(gate));
    ASSERT_TRUE(runtime.RequestDetach(zone));
    runtime.FlushLifecycleRequests();
    FinishResidency(runtime);

    ZoneStateStore& store = runtime.Entities().GetResource<ZoneStateStore>();
    EXPECT_TRUE(store.IsRecordedDestroyed(ScopeOf(store, zone), weapon)) << "gone for the session";
    const std::vector<DurableLevelState> durable = store.ExportDurable();
    ASSERT_EQ(durable.size(), 1u);
    ASSERT_EQ(durable[0].Zones.size(), 1u);
    EXPECT_EQ(DestroyedIn(durable[0].Zones[0]), std::vector{ gate }) << "only the gate is never forgotten";
}

TEST(ZoneStateMemory, AnAuthoredEntityStillLiveElsewhereIsNotMadeAgainWhenItsZoneReturns)
{
    WorldComponentSchema schema;
    schema.Add<PersistentIdComponent>();
    schema.Add<ZoneStateLifetime>();
    schema.Seal();
    RuntimeWorld runtime(schema);
    LoggingProvider logging;
    CapturedLog& warnings = logging.AddSink<CapturedLog>();
    SceneSerializationContext context{ logging };
    const ComponentSerializerRegistry serializers;

    const ZoneId zone{ 46 };
    const PersistentEntityId lantern{ 0x700 };
    EntityBuildPackage package;
    const PackageEntityId root = package.CreateEntity();
    ASSERT_TRUE(package.AddComponent<PersistentIdComponent>(root, { lantern }));
    ASSERT_TRUE(package.SetPersistentId(root, lantern));
    ASSERT_TRUE(package.AddComponent<ZoneStateLifetime>(root, { ZoneStateForgetting::AtDetach }));
    const auto import = [&] {
        ZoneImportError error;
        ASSERT_TRUE(ImportZonePackage(runtime, schema, zone, package, serializers, context, LogicOnly(), &error,
                                      ScopeOf(runtime, zone)))
            << error.Message;
        FinishResidency(runtime);
    };
    import();
    auto& index = runtime.Entities().GetResource<PersistentEntityIndex>();
    const EntityId carried = index.TryResolve(lantern);
    ASSERT_TRUE(carried.IsValid());
    ASSERT_TRUE(runtime.Entities().MoveEntityToPartition(carried, PersistentStoragePartition))
        << "as an attachment to a body in the persistent partition moves it";

    ASSERT_TRUE(runtime.RequestDetach(zone));
    runtime.FlushLifecycleRequests();
    FinishResidency(runtime);
    ASSERT_TRUE(runtime.Entities().IsAlive(carried));
    import();

    EXPECT_EQ(index.TryResolve(lantern), carried) << "one live entity per persistent id";
    EXPECT_EQ(index.CollisionCount(), 0u);
    EXPECT_EQ(AliveCount(runtime.Entities()), 1u);
    EXPECT_GE(warnings.Count(LogLevel::Warning, "already has its id"), 1u) << "the skip is reported";
}

TEST(ZoneStateMemory, DestroyedEntityStaysDestroyedAcrossRestream)
{
    const WorldComponentSchema schema = IdentityOnlySchema();
    RuntimeWorld runtime(schema);

    const ZoneId zone{ 42 };
    const PersistentEntityId pickup{ 0x100 };
    const PersistentEntityId door{ 0x200 };
    const std::array ids{ pickup, door };

    ZoneImportError error;
    ASSERT_TRUE(ImportZonePackage(
        runtime, schema, zone, MakeIdentifiedPackage(ids), LogicOnly(), &error, ScopeOf(runtime, zone)))
        << error.Message;
    FinishResidency(runtime);

    auto* index = runtime.Entities().TryGetResource<PersistentEntityIndex>();
    ASSERT_NE(index, nullptr);
    const EntityId pickupEntity = index->TryResolve(pickup);
    ASSERT_TRUE(pickupEntity.IsValid());

    // The simulation consumes the pickup, then the player walks far enough
    // that the zone streams out.
    runtime.Entities().DestroyEntity(pickupEntity);
    ASSERT_TRUE(runtime.RequestDetach(zone));
    runtime.FlushLifecycleRequests();
    FinishResidency(runtime);
    ASSERT_EQ(AliveCount(runtime.Entities()), 0u);

    // Backtracking streams the zone back in from the same cooked package.
    ASSERT_TRUE(ImportZonePackage(
        runtime, schema, zone, MakeIdentifiedPackage(ids), LogicOnly(), &error, ScopeOf(runtime, zone)))
        << error.Message;
    FinishResidency(runtime);

    EXPECT_FALSE(index->TryResolve(pickup).IsValid())
        << "a consumed entity must not be resurrected by a restream";
    EXPECT_TRUE(index->TryResolve(door).IsValid());
    EXPECT_EQ(AliveCount(runtime.Entities()), 1u);
}

TEST(ZoneStateMemory, AListThisBuildDoesNotReadSurvivesTheZonesRoundTripByteForByte)
{
    const WorldComponentSchema schema = IdentityOnlySchema();
    RuntimeWorld runtime(schema);
    const ZoneId zone{ 45 };
    const ZoneStateList occupied{ "occupied", 3, { std::byte{ 4 }, std::byte{ 2 } } };
    ZoneStateStore& store = runtime.Entities().GetResource<ZoneStateStore>();
    store.Install(std::vector{ DurableLevelState{ kGarden, { DurableZoneState{ zone, EncodeZoneLists(std::span(&occupied, 1)), nullptr } } } });

    const std::array ids{ PersistentEntityId{ 0x700 }, PersistentEntityId{ 0x701 } };
    ZoneImportError error;
    ASSERT_TRUE(ImportZonePackage(runtime, schema, zone, MakeIdentifiedPackage(ids), LogicOnly(), &error,
                                  ScopeOf(runtime, zone)))
        << error.Message;
    FinishResidency(runtime);
    runtime.Entities().DestroyEntity(runtime.Entities().GetResource<PersistentEntityIndex>().TryResolve(ids[0]));
    ASSERT_TRUE(runtime.RequestDetach(zone));
    runtime.FlushLifecycleRequests();
    FinishResidency(runtime);

    const std::vector<DurableLevelState> durable = store.ExportDurable();
    ASSERT_EQ(durable.size(), 1u);
    const std::optional<std::vector<ZoneStateList>> lists = DecodeZoneLists(*durable[0].Zones[0].Lists);
    ASSERT_TRUE(lists.has_value());
    EXPECT_EQ(std::ranges::count(*lists, occupied), 1) << "carried as read";
    EXPECT_EQ(DestroyedIn(durable[0].Zones[0]), std::vector{ ids[0] });
}

TEST(ZoneStateMemory, ADepartedListInASaveIsCarriedUnreadAndHidesNothingItNames)
{
    const WorldComponentSchema schema = IdentityOnlySchema();
    RuntimeWorld runtime(schema);
    const ZoneId zone{ 46 };
    const std::array ids{ PersistentEntityId{ 0x710 }, PersistentEntityId{ 0x711 } };
    const ZoneStateList destroyed{ "destroyed", 1, EncodeIdList(std::span(&ids[0], 1)) };
    const ZoneStateList departed{ "departed", 1, EncodeIdList(std::span(&ids[1], 1)) };
    const std::array lists{ destroyed, departed };
    ZoneStateStore& store = runtime.Entities().GetResource<ZoneStateStore>();
    store.Install(std::vector{ DurableLevelState{ kGarden, { DurableZoneState{ zone, EncodeZoneLists(lists), nullptr } } } });

    ZoneImportError error;
    ASSERT_TRUE(ImportZonePackage(runtime, schema, zone, MakeIdentifiedPackage(ids), LogicOnly(), &error,
                                  ScopeOf(runtime, zone)))
        << error.Message;
    FinishResidency(runtime);
    const PersistentEntityIndex& index = runtime.Entities().GetResource<PersistentEntityIndex>();
    EXPECT_FALSE(index.TryResolve(ids[0]).IsValid()) << "the destroyed list still applies";
    EXPECT_TRUE(index.TryResolve(ids[1]).IsValid()) << "the departed list hid an entity";
    ASSERT_TRUE(runtime.RequestDetach(zone));
    runtime.FlushLifecycleRequests();
    FinishResidency(runtime);

    const std::vector<DurableLevelState> durable = store.ExportDurable();
    ASSERT_EQ(durable.size(), 1u);
    const std::optional<std::vector<ZoneStateList>> written = DecodeZoneLists(*durable[0].Zones[0].Lists);
    ASSERT_TRUE(written.has_value());
    EXPECT_EQ(std::ranges::count(*written, departed), 1) << "carried as read";
    EXPECT_EQ(DestroyedIn(durable[0].Zones[0]), std::vector{ ids[0] });
}

TEST(ZoneStateMemory, UntouchedZoneRestreamsVerbatim)
{
    const WorldComponentSchema schema = IdentityOnlySchema();
    RuntimeWorld runtime(schema);

    const ZoneId zone{ 43 };
    const std::array ids{ PersistentEntityId{ 0x300 }, PersistentEntityId{ 0x400 } };

    ZoneImportError error;
    ASSERT_TRUE(ImportZonePackage(
        runtime, schema, zone, MakeIdentifiedPackage(ids), LogicOnly(), &error, ScopeOf(runtime, zone)))
        << error.Message;
    FinishResidency(runtime);

    ASSERT_TRUE(runtime.RequestDetach(zone));
    runtime.FlushLifecycleRequests();
    FinishResidency(runtime);

    ASSERT_TRUE(ImportZonePackage(
        runtime, schema, zone, MakeIdentifiedPackage(ids), LogicOnly(), &error, ScopeOf(runtime, zone)))
        << error.Message;
    FinishResidency(runtime);

    EXPECT_EQ(AliveCount(runtime.Entities()), ids.size());
}

// The package carries identity twice — as import metadata consulted before the
// row exists, and as the component the index registers afterwards. They decide
// different things, so a package where they disagree would suppress under one
// identity and resolve under the other.
TEST(ZonePackageIdentity, MetadataDisagreeingWithTheComponentFailsImport)
{
    const WorldComponentSchema schema = IdentityOnlySchema();
    RuntimeWorld runtime(schema);

    EntityBuildPackage package;
    const PackageEntityId local = package.CreateEntity();
    ASSERT_TRUE(package.AddComponent<PersistentIdComponent>(
        local, { PersistentEntityId{ 0xaaa } }));
    ASSERT_TRUE(package.SetPersistentId(local, PersistentEntityId{ 0xbbb }));

    ZoneImportError error;
    EXPECT_FALSE(ImportZonePackage(
        runtime, schema, ZoneId{ 51 }, package, LogicOnly(), &error));
    EXPECT_NE(error.Message.find("identity metadata"), std::string::npos)
        << error.Message;
    EXPECT_EQ(AliveCount(runtime.Entities()), 0u)
        << "a rejected package must leave no partially imported rows";
}

TEST(ZonePackageIdentity, MetadataWithoutTheComponentFailsImport)
{
    const WorldComponentSchema schema = IdentityOnlySchema();
    RuntimeWorld runtime(schema);

    EntityBuildPackage package;
    const PackageEntityId local = package.CreateEntity();
    ASSERT_TRUE(package.SetPersistentId(local, PersistentEntityId{ 0xccc }));

    ZoneImportError error;
    EXPECT_FALSE(ImportZonePackage(
        runtime, schema, ZoneId{ 52 }, package, LogicOnly(), &error));
    EXPECT_NE(error.Message.find("identity metadata"), std::string::npos)
        << error.Message;
}

TEST(ZonePackageIdentity, ComponentWithoutMetadataFailsImport)
{
    const WorldComponentSchema schema = IdentityOnlySchema();
    RuntimeWorld runtime(schema);

    // The dangerous direction: the entity would register in the index but never
    // be reachable by suppression, so destroying it would not survive a restream.
    EntityBuildPackage package;
    const PackageEntityId local = package.CreateEntity();
    ASSERT_TRUE(package.AddComponent<PersistentIdComponent>(
        local, { PersistentEntityId{ 0xddd } }));

    ZoneImportError error;
    EXPECT_FALSE(ImportZonePackage(
        runtime, schema, ZoneId{ 53 }, package, LogicOnly(), &error));
    EXPECT_NE(error.Message.find("identity metadata"), std::string::npos)
        << error.Message;
}

// Content holding a runtime-namespace id could collide with what the mint hands out next.
TEST(ZonePackageIdentity, ARuntimeNamespaceIdInContentFailsImport)
{
    const WorldComponentSchema schema = IdentityOnlySchema();
    RuntimeWorld runtime(schema);
    const PersistentEntityId reserved{ PersistentEntityIdRuntimeBit | 0x1 };
    EntityBuildPackage package;
    const PackageEntityId local = package.CreateEntity();
    ASSERT_TRUE(package.AddComponent<PersistentIdComponent>(local, { reserved }));
    ASSERT_TRUE(package.SetPersistentId(local, reserved));

    ZoneImportError error;
    EXPECT_FALSE(ImportZonePackage(runtime, schema, ZoneId{ 55 }, package, LogicOnly(), &error));
    EXPECT_NE(error.Message.find("runtime namespace"), std::string::npos) << error.Message;
    EXPECT_EQ(AliveCount(runtime.Entities()), 0u);
}

TEST(ZonePackageIdentity, UnidentifiedEntitiesImportNormally)
{
    // Cook-generated content (cell meshes, lightmap entities) carries no
    // identity at all, and agreement must read that as agreement.
    const WorldComponentSchema schema = IdentityOnlySchema();
    RuntimeWorld runtime(schema);

    EntityBuildPackage package;
    (void)package.CreateEntity();

    ZoneImportError error;
    EXPECT_TRUE(ImportZonePackage(
        runtime, schema, ZoneId{ 54 }, package, LogicOnly(), &error))
        << error.Message;
    FinishResidency(runtime);
    EXPECT_EQ(AliveCount(runtime.Entities()), 1u);
}

// Counted as authored, it would be recorded destroyed when the zone detaches.
TEST(ZonePackageIdentity, AClientImportSkipsWhatOnlyTheAuthorityMaterializes)
{
    const WorldComponentSchema schema = [] {
        WorldComponentSchema made;
        made.Add<PersistentIdComponent>();
        made.Add<MaterializedMarker>();
        made.Seal();
        return made;
    }();
    RuntimeWorld runtime(schema);
    runtime.Entities().SetResource(SimulationAuthority{ .Authoritative = false, .TickOffset = 0 });

    EntityBuildPackage package;
    const PackageEntityId chestContents = package.CreateEntity();
    ASSERT_TRUE(package.AddComponent<PersistentIdComponent>(chestContents, { PersistentEntityId{ 0xa1 } }));
    ASSERT_TRUE(package.SetPersistentId(chestContents, PersistentEntityId{ 0xa1 }));
    ASSERT_TRUE(package.AddComponent<MaterializedMarker>(chestContents, { 7 }));
    const PackageEntityId chest = package.CreateEntity();
    ASSERT_TRUE(package.AddComponent<PersistentIdComponent>(chest, { PersistentEntityId{ 0xb1 } }));
    ASSERT_TRUE(package.SetPersistentId(chest, PersistentEntityId{ 0xb1 }));

    const ZoneId zone{ 60 };
    ZoneImportError error;
    ASSERT_TRUE(ImportZonePackage(runtime, schema, zone, package, LogicOnly(), &error, ScopeOf(runtime, zone)))
        << error.Message;
    EXPECT_EQ(AliveCount(runtime.Entities()), 1u);
    const PersistentEntityIndex& index = runtime.Entities().GetResource<PersistentEntityIndex>();
    EXPECT_TRUE(index.TryResolve(PersistentEntityId{ 0xb1 }).IsValid());
    EXPECT_FALSE(index.TryResolve(PersistentEntityId{ 0xa1 }).IsValid());

    ZoneStateStore& store = runtime.Entities().GetResource<ZoneStateStore>();
    const std::array live{ PersistentEntityId{ 0xb1 } };
    store.RecordCapture(ScopeOf(store, zone), live, ZoneCapture::Detach);
    EXPECT_FALSE(store.IsRecordedDestroyed(ScopeOf(store, zone), PersistentEntityId{ 0xa1 }))
        << "what the client never imported is not what it destroyed";
}

TEST(ZonePackageIdentity, TheAuthorityImportsWhatItMaterializes)
{
    const WorldComponentSchema schema = [] {
        WorldComponentSchema made;
        made.Add<PersistentIdComponent>();
        made.Add<MaterializedMarker>();
        made.Seal();
        return made;
    }();
    RuntimeWorld runtime(schema);
    EntityBuildPackage package;
    const PackageEntityId contents = package.CreateEntity();
    ASSERT_TRUE(package.AddComponent<MaterializedMarker>(contents, { 7 }));
    ZoneImportError error;
    ASSERT_TRUE(ImportZonePackage(runtime, schema, ZoneId{ 61 }, package, LogicOnly(), &error)) << error.Message;
    EXPECT_EQ(AliveCount(runtime.Entities()), 1u);
}
