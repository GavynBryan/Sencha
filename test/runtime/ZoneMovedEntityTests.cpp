#include "CapturedLog.h"

#include <abilities/AbilityKit.h>
#include <core/logging/LoggingProvider.h>
#include <core/serialization/Serialize.h>
#include <math/MathSchemas.h>
#include <ecs/WorldComponentSchema.h>
#include <inventory/Inventory.h>
#include <inventory/InventoryComponents.h>
#include <inventory/InventoryKit.h>
#include <world/ComponentRegistrar.h>
#include <world/RuntimeComponentSchema.h>
#include <world/RuntimeWorld.h>
#include <world/SimulationAuthority.h>
#include <world/build/EntityBuildPackage.h>
#include <world/held/HeldRecords.h>
#include <world/identity/PersistentEntityIndex.h>
#include <world/identity/PersistentIdComponent.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <world/serialization/SceneSerializationContext.h>
#include <world/transform/TransformComponents.h>
#include <zone/WorldPartitionIds.h>
#include <zone/ZonePackageImporter.h>
#include <zone/ZoneStateLifetime.h>
#include <zone/ZoneStateLists.h>
#include <zone/ZoneStateMemory.h>
#include <zone/ZoneStateStore.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <optional>
#include <string>
#include <vector>

namespace
{
    constexpr ZoneParticipation kLogic{ .Visible = false, .Physics = false, .Logic = true, .Audio = false };
    constexpr ZoneId kRoom{ 0x71 };
    constexpr ZoneId kHall{ 0x72 };
    constexpr ZoneId kGate{ 0x73 };
    const LevelReference kLevel{ .Kind = LevelKind::World, .Name = "manor" };
    constexpr PersistentEntityId kCrate{ 0xC0 };
    constexpr PersistentEntityId kLid{ 0xC1 };
    constexpr PersistentEntityId kBench{ 0xB0 };
    const Vec3d kAuthoredSpot{ 1.0, 0.0, 1.0 };
    const Vec3d kInTheHall{ 9.0, 0.0, 2.0 };

    WorldComponentSchema SchemaWith(ComponentSerializerRegistry& serializers)
    {
        WorldComponentSchema schema;
        ComponentRegistrar registrar(&schema, &serializers, nullptr);
        RegisterEngineComponents(registrar);
        schema.Seal();
        return schema;
    }

    PackageEntityId Authored(EntityBuildPackage& package, PersistentEntityId id, Vec3d at)
    {
        const PackageEntityId entity = package.CreateEntity();
        EXPECT_TRUE(package.AddComponent<PersistentIdComponent>(entity, { id }));
        EXPECT_TRUE(package.SetPersistentId(entity, id));
        JsonValue::Object local;
        local.emplace_back("local", ToJson(Transform3f::Translation(at)));
        EXPECT_TRUE(package.SetSerializedComponent(entity, ResolveComponentTypeId<LocalTransform>(),
                                                   JsonValue(std::move(local))));
        return entity;
    }

    // The room authors a crate with a lid on it; the hall and the gate author a bench each.
    EntityBuildPackage Package(ZoneId zone, std::optional<ZoneStateForgetting> crateLifetime)
    {
        EntityBuildPackage package;
        if (zone != kRoom)
        {
            (void)Authored(package, PersistentEntityId{ kBench.Value + zone.Value }, Vec3d{});
            return package;
        }
        const PackageEntityId crate = Authored(package, kCrate, kAuthoredSpot);
        EXPECT_TRUE(package.AddComponent<ItemContainer>(crate, ItemContainer{}));
        if (crateLifetime.has_value())
        {
            EXPECT_TRUE(package.AddComponent<ZoneStateLifetime>(
                crate, ZoneStateLifetime{ *crateLifetime, ZoneStatePlacement::Kept }));
        }
        const PackageEntityId lid = Authored(package, kLid, Vec3d{ 0.0, 0.5, 0.0 });
        EXPECT_TRUE(package.SetParent(lid, crate));
        return package;
    }

    struct ManorWorld
    {
        explicit ManorWorld(std::optional<ZoneStateForgetting> crateLifetime = ZoneStateForgetting::Never,
                            bool keepsLevelState = true)
            : Log(Logging.AddSink<CapturedLog>())
            , Context(Logging)
            , Schema(SchemaWith(Serializers))
            , Runtime(Schema)
            , CrateLifetime(crateLifetime)
        {
            World& world = Entities();
            RegisterAbilityKit(world);
            InstallInventoryVocabulary(world);
            Coin = world.GetResource<ItemRegistry>().Define("asset://items/coin.sdata",
                                                            ItemDefinition{ .Name = "Coin", .StackMax = 1 });
            world.SetResource(ZoneStateSerialization{ .Serializers = &Serializers, .Context = &Context });
            Store().KeepLevelState(keepsLevelState);
        }

        World& Entities() { return Runtime.Entities(); }
        ZoneStateStore& Store() { return Entities().GetResource<ZoneStateStore>(); }
        ZoneStateScope Scope(ZoneId zone) { return Store().Scope(kLevel, zone); }
        EntityId Resolve(PersistentEntityId id) { return Entities().GetResource<PersistentEntityIndex>().TryResolve(id); }
        PersistentEntityId IdOf(EntityId entity) { return Entities().TryGet<PersistentIdComponent>(entity)->Id; }

        void Finish()
        {
            Runtime.FlushLifecycleRequests();
            (void)Runtime.BeginResidencyProcessing();
            Runtime.FinalizeResidencyProcessing();
        }

        void Import(ZoneId zone)
        {
            ZoneImportError error;
            ASSERT_TRUE(ImportZonePackage(Runtime, Schema, zone, Package(zone, CrateLifetime), Serializers, Context,
                                          kLogic, &error, Scope(zone)))
                << error.Message;
            Finish();
        }

        void Detach(ZoneId zone)
        {
            ASSERT_TRUE(Runtime.RequestDetach(zone));
            Finish();
        }

        void Capture(ZoneId zone)
        {
            CaptureZoneState(Entities(), Scope(zone), IdentifiedEntitiesIn(Entities(), Runtime.FindZone(zone)->Partition),
                             ZoneCapture::Live);
        }

        // Puts the crate somewhere in `zone`, as a push through a dock would.
        void Push(ZoneId zone, Vec3d to)
        {
            const EntityId crate = Resolve(kCrate);
            ASSERT_TRUE(crate.IsValid());
            Entities().TryGet<LocalTransform>(crate)->Value = Transform3f::Translation(to);
            ASSERT_TRUE(Runtime.MoveEntityToZone(crate, zone));
        }

        [[nodiscard]] std::size_t Live(PersistentEntityId id)
        {
            std::size_t count = 0;
            Entities().ForEachComponent<PersistentIdComponent>([&](EntityId, const PersistentIdComponent& identity) {
                count += identity.Id == id ? 1 : 0;
            });
            return count;
        }

        [[nodiscard]] bool In(PersistentEntityId id, ZoneId zone)
        {
            const EntityId entity = Resolve(id);
            return entity.IsValid() && Runtime.ZoneOf(entity) == zone;
        }

        [[nodiscard]] Vec3d WhereIs(PersistentEntityId id)
        {
            const EntityId entity = Resolve(id);
            return entity.IsValid() ? Entities().TryGet<LocalTransform>(entity)->Value.Position : Vec3d{ -1e9f, 0, 0 };
        }

        // The store's invariant: an authored id is at most one of a live entity, or a member of the
        // absent zone its origin's pointer names.
        [[nodiscard]] std::size_t Instances(PersistentEntityId id)
        {
            std::size_t count = Live(id);
            const ZoneId holder = Store().MovedHolderOf(Scope(kRoom), id);
            if (holder.IsValid() && Runtime.FindZone(holder) == nullptr
                && Store().GainedMemberOf(Scope(holder), id) != nullptr)
                ++count;
            return count;
        }

        [[nodiscard]] std::vector<std::string> ListsOf(ZoneId zone)
        {
            std::vector<std::string> names;
            for (const DurableLevelState& level : Store().ExportDurable())
                for (const DurableZoneState& state : level.Zones)
                    if (state.Zone == zone && state.Lists != nullptr)
                        for (const ZoneStateList& list :
                             DecodeZoneLists(*state.Lists).value_or(std::vector<ZoneStateList>{}))
                            names.push_back(list.Name);
            return names;
        }

        LoggingProvider Logging;
        CapturedLog& Log;
        SceneSerializationContext Context;
        ComponentSerializerRegistry Serializers;
        WorldComponentSchema Schema;
        RuntimeWorld Runtime;
        std::optional<ZoneStateForgetting> CrateLifetime;
        ItemId Coin;
    };

    class ZoneMovedEntity : public ::testing::Test, public ManorWorld
    {
    };

    bool Near(Vec3d a, Vec3d b) { return (a - b).Magnitude() < 1e-4f; }
}

TEST(ZoneMovedLists, APointerIsItsIdThenTheZoneHoldingIt)
{
    const std::vector<MovedZonePointer> pointers{ { kCrate, kHall }, { kLid, kGate } };
    const std::vector<std::byte> payload = EncodeMovedList(pointers);
    ASSERT_EQ(payload.size(), sizeof(std::uint32_t) + 2 * 2 * sizeof(std::uint64_t));
    EXPECT_EQ(DecodeMovedList(payload), pointers);
    std::vector<std::byte> cut = payload;
    cut.pop_back();
    EXPECT_FALSE(DecodeMovedList(cut).has_value());
    EXPECT_TRUE(IsKnownZoneList(kMovedZoneList));
    EXPECT_TRUE(IsMadeGainedForm(kMovedGainedForm));
}

TEST_F(ZoneMovedEntity, ACrateMovedIntoTheHallIsMadeThereOnceWithItsLidAfterBothZonesUnloadAndTheRoomReturnsFirst)
{
    Import(kRoom);
    Import(kHall);
    Push(kHall, kInTheHall);
    EXPECT_TRUE(In(kLid, kHall)) << "the lid goes with the crate it sits on";

    Detach(kHall);
    Detach(kRoom);
    EXPECT_EQ(Instances(kCrate), 1u);
    EXPECT_EQ(Instances(kLid), 1u);

    Import(kRoom);
    EXPECT_EQ(Live(kCrate), 0u) << "the room made the crate the hall holds";
    EXPECT_EQ(Live(kLid), 0u);
    EXPECT_FALSE(Store().IsRecordedDestroyed(Scope(kRoom), kCrate)) << "a moved crate is not a destroyed one";

    Import(kHall);
    EXPECT_EQ(Live(kCrate), 1u);
    EXPECT_TRUE(In(kCrate, kHall));
    EXPECT_TRUE(Near(WhereIs(kCrate), kInTheHall));
    ASSERT_TRUE(In(kLid, kHall));
    const Parent* parent = Entities().TryGet<Parent>(Resolve(kLid));
    ASSERT_NE(parent, nullptr) << "the lid came back off its crate";
    EXPECT_EQ(parent->Entity, Resolve(kCrate));
    EXPECT_TRUE(Near(WhereIs(kLid), Vec3d(0.0, 0.5, 0.0))) << "the lid keeps its place on the crate";
    EXPECT_TRUE(Log.Errors().empty());
}

TEST_F(ZoneMovedEntity, ACrateMovedIntoTheHallIsMadeThereOnceWhenTheHallReturnsBeforeItsRoom)
{
    Import(kRoom);
    Import(kHall);
    Push(kHall, kInTheHall);
    Detach(kRoom);
    Detach(kHall);

    Import(kHall);
    EXPECT_TRUE(In(kCrate, kHall)) << "the hall's member needs only the room's record, not the room";
    Import(kRoom);
    EXPECT_EQ(Live(kCrate), 1u);
    EXPECT_EQ(Live(kLid), 1u);
    EXPECT_TRUE(In(kCrate, kHall));
}

// Without the import's skip for a pointed id, the room makes its crate at home and the hall's
// member is then refused for the live id: the crate is back where it started.
TEST_F(ZoneMovedEntity, TheRoomDoesNotMakeAgainACrateTheHallHoldsWhetherTheCrateIsAliveOrAway)
{
    Import(kRoom);
    Import(kHall);
    Push(kHall, kInTheHall);

    Detach(kRoom);
    Import(kRoom);
    EXPECT_EQ(Live(kCrate), 1u) << "walking back into the room made the crate again beside the one in the hall";
    EXPECT_TRUE(In(kCrate, kHall));

    Detach(kHall);
    Detach(kRoom);
    Import(kRoom);
    EXPECT_EQ(Live(kCrate), 0u) << "the room made the crate while the hall held it";
    Import(kHall);
    EXPECT_EQ(Live(kCrate), 1u);
    EXPECT_TRUE(In(kCrate, kHall)) << "the crate is not where it was left";
    EXPECT_EQ(Instances(kCrate), 1u);
}

TEST_F(ZoneMovedEntity, ACrateBroughtHomeIsKeptByItsRoomAsAChangeAndNoZonePointsAtIt)
{
    Import(kRoom);
    Import(kHall);
    Push(kHall, kInTheHall);
    Push(kRoom, Vec3d{ 3.0, 0.0, 1.0 });
    EXPECT_FALSE(Store().MovedHolderOf(Scope(kRoom), kCrate).IsValid());
    EXPECT_FALSE(Store().MovedMemberOf(Scope(kHall), kCrate).has_value());

    Detach(kHall);
    Detach(kRoom);
    const std::vector<std::string> roomLists = ListsOf(kRoom);
    EXPECT_TRUE(std::ranges::find(roomLists, kChangedZoneList) != roomLists.end());
    EXPECT_TRUE(std::ranges::find(roomLists, kMovedZoneList) == roomLists.end());
    EXPECT_TRUE(ListsOf(kHall).empty()) << "the hall keeps nothing of a crate it no longer holds";

    Import(kRoom);
    Import(kHall);
    EXPECT_EQ(Live(kCrate), 1u);
    EXPECT_TRUE(In(kCrate, kRoom));
    EXPECT_TRUE(Near(WhereIs(kCrate), Vec3d(3.0, 0.0, 1.0)));
}

// The room unloaded and came back while the crate was in the hall, so the room's residency did not make it.
// Brought home then, the room holds it as its own member until the room's next import makes it from content
// with that record over it: an authored change again, not a whole record for good.
TEST_F(ZoneMovedEntity, ACrateBroughtHomeToARoomThatDidNotMakeItIsAnAuthoredChangeAgainAfterTheRoomReturns)
{
    Import(kRoom);
    Import(kHall);
    Push(kHall, kInTheHall);
    Detach(kRoom);
    Import(kRoom);
    Push(kRoom, Vec3d{ 3.0, 0.0, 1.0 });
    Detach(kRoom);

    Import(kRoom);
    EXPECT_EQ(Live(kCrate), 1u);
    EXPECT_TRUE(In(kCrate, kRoom));
    EXPECT_TRUE(Near(WhereIs(kCrate), Vec3d(3.0, 0.0, 1.0)));
    EXPECT_FALSE(Store().MovedHolderOf(Scope(kRoom), kCrate).IsValid()) << "the room still points at itself";
    Detach(kRoom);
    const std::vector<std::string> roomLists = ListsOf(kRoom);
    EXPECT_TRUE(std::ranges::find(roomLists, kChangedZoneList) != roomLists.end()) << "the crate is not a change";
    EXPECT_TRUE(std::ranges::find(roomLists, kMovedZoneList) == roomLists.end());
    EXPECT_TRUE(std::ranges::find(roomLists, kGainedZoneList) == roomLists.end()) << "the crate is still written whole";

    Import(kRoom);
    EXPECT_EQ(Live(kCrate), 1u);
    EXPECT_TRUE(Near(WhereIs(kCrate), Vec3d(3.0, 0.0, 1.0)));
}

TEST_F(ZoneMovedEntity, ACrateCarriedOnIntoAThirdZoneIsPointedAtThatZoneAndTheHallKeepsNothing)
{
    Import(kRoom);
    Import(kHall);
    Import(kGate);
    Push(kHall, kInTheHall);
    Push(kGate, Vec3d{ 20.0, 0.0, 0.0 });
    EXPECT_EQ(Store().MovedHolderOf(Scope(kRoom), kCrate), kGate);
    EXPECT_FALSE(Store().MovedMemberOf(Scope(kHall), kCrate).has_value());
    EXPECT_EQ(Store().MovedMemberOf(Scope(kGate), kCrate)->Origin, kRoom);

    Detach(kGate);
    Detach(kHall);
    Detach(kRoom);
    Import(kHall);
    Import(kRoom);
    EXPECT_EQ(Live(kCrate), 0u);
    Import(kGate);
    EXPECT_TRUE(In(kCrate, kGate));
    EXPECT_EQ(Live(kCrate), 1u);
}

TEST_F(ZoneMovedEntity, ACrateDestroyedInTheHallIsRecordedDestroyedByItsRoomWhetherOrNotTheRoomIsLoaded)
{
    Import(kRoom);
    Import(kHall);
    Push(kHall, kInTheHall);
    Entities().DestroyEntity(Resolve(kLid));
    Detach(kRoom);
    Entities().DestroyEntity(Resolve(kCrate));
    Detach(kHall);
    EXPECT_TRUE(Store().IsRecordedDestroyed(Scope(kRoom), kCrate)) << "destroyed while its room was away";
    EXPECT_TRUE(Store().IsRecordedDestroyed(Scope(kRoom), kLid));
    EXPECT_FALSE(Store().MovedHolderOf(Scope(kRoom), kCrate).IsValid());

    Import(kRoom);
    Import(kHall);
    EXPECT_EQ(Live(kCrate), 0u);
    EXPECT_EQ(Live(kLid), 0u);
}

TEST_F(ZoneMovedEntity, ACrateDestroyedInTheHallWhileItsRoomIsLoadedIsRecordedDestroyedAtTheHallsCapture)
{
    Import(kRoom);
    Import(kHall);
    Push(kHall, kInTheHall);
    Entities().DestroyEntity(Resolve(kLid));
    Entities().DestroyEntity(Resolve(kCrate));
    Capture(kHall);
    EXPECT_TRUE(Store().IsRecordedDestroyed(Scope(kRoom), kCrate));
    Capture(kRoom);
    EXPECT_TRUE(Store().IsRecordedDestroyed(Scope(kRoom), kCrate)) << "the room's own capture agrees";
}

TEST_F(ZoneMovedEntity, ASaveHoldsTheRoomsPointerAndTheHallsMemberAndAFreshWorldGetsTheCrateBackInTheHall)
{
    Import(kRoom);
    Import(kHall);
    Push(kHall, kInTheHall);
    Capture(kRoom);
    Capture(kHall);
    const std::vector<DurableLevelState> saved = Store().ExportDurable();
    const std::vector<std::string> room = ListsOf(kRoom);
    const std::vector<std::string> hall = ListsOf(kHall);
    EXPECT_EQ(room, std::vector<std::string>{ std::string(kMovedZoneList) });
    EXPECT_EQ(hall, std::vector<std::string>{ std::string(kGainedZoneList) });

    ManorWorld fresh;
    fresh.Store().Install(saved);
    fresh.Import(kHall);
    fresh.Import(kRoom);
    EXPECT_EQ(fresh.Live(kCrate), 1u);
    EXPECT_TRUE(fresh.In(kCrate, kHall));
    EXPECT_TRUE(fresh.In(kLid, kHall));
    EXPECT_TRUE(Near(fresh.WhereIs(kCrate), kInTheHall));
}

// A restore read back and saved again before anything changes writes what was read, byte for byte, the moved
// list, the moved member and a hunt included.
TEST_F(ZoneMovedEntity, ASaveRestoredAndSavedAgainIsTheSameBytes)
{
    Import(kRoom);
    Import(kHall);
    Push(kHall, kInTheHall);
    Capture(kRoom);
    Capture(kHall);
    Store().RecordHunt(Scope(kHall),
                       HuntingZoneEntry{ .Id = kLid, .Next = DockId{ 0x101 }, .SecondsLeft = 1.5f, .Speed = 3.0f,
                                         .Lift = 0.9f, .Profile = "navigation.profile.small", .Quarry = kCrate,
                                         .Position = kInTheHall, .Replicated = true },
                       ZoneStateForgetting::Never);
    const auto bytesOf = [](const std::vector<DurableLevelState>& levels) {
        std::vector<std::pair<std::uint64_t, std::vector<std::byte>>> zones;
        for (const DurableLevelState& level : levels)
            for (const DurableZoneState& zone : level.Zones)
                zones.emplace_back(zone.Zone.Value, zone.Lists != nullptr ? *zone.Lists : std::vector<std::byte>{});
        return zones;
    };
    const std::vector<DurableLevelState> saved = Store().ExportDurable();
    ASSERT_EQ(bytesOf(saved).size(), 2u);

    ManorWorld restored;
    restored.Store().Install(saved);
    EXPECT_EQ(bytesOf(restored.Store().ExportDurable()), bytesOf(saved)) << "installing alone changed the bytes";
    restored.Import(kRoom);
    restored.Import(kHall);
    restored.Capture(kRoom);
    restored.Capture(kHall);
    EXPECT_EQ(bytesOf(restored.Store().ExportDurable()), bytesOf(saved))
        << "the restored zones, captured unchanged, wrote other bytes";
}

TEST_F(ZoneMovedEntity, AMovedCratesRecordsKeepTheirIdsAcrossTheHallsRoundTripAndASave)
{
    Import(kRoom);
    Import(kHall);
    Inventory items(Entities(), FixedSimTime{});
    (void)items.Give(Resolve(kCrate), Coin, 2);
    SettleHeldRecords(Entities());
    std::vector<PersistentEntityId> coins;
    for (const EntityId coin : ItemsIn(Entities(), Resolve(kCrate)))
        coins.push_back(IdOf(coin));
    ASSERT_EQ(coins.size(), 2u);
    Push(kHall, kInTheHall);

    Detach(kHall);
    Import(kHall);
    std::vector<PersistentEntityId> back;
    for (const EntityId coin : ItemsIn(Entities(), Resolve(kCrate)))
        back.push_back(IdOf(coin));
    EXPECT_EQ(back, coins) << "the crate's coins came back with other ids";

    Detach(kHall);
    ManorWorld fresh;
    fresh.Store().Install(Store().ExportDurable());
    fresh.Import(kRoom);
    fresh.Import(kHall);
    std::vector<PersistentEntityId> restored;
    for (const EntityId coin : ItemsIn(fresh.Entities(), fresh.Resolve(kCrate)))
        restored.push_back(fresh.IdOf(coin));
    EXPECT_EQ(restored, coins);
}

TEST(ZoneMovedLifetime, ANeverForgottenCrateIsInTheHallAfterASaveAnAtRestoreOneOnlyUntilARestoreAndAnAtDetachOneNotPastTheHall)
{
    struct Case
    {
        std::optional<ZoneStateForgetting> Lifetime;
        bool InTheHallAfterItsUnload;
        bool InTheHallAfterARestore;
    };
    const std::vector<Case> cases{
        { ZoneStateForgetting::Never, true, true },
        { std::nullopt, true, true },
        { ZoneStateForgetting::AtRestore, true, false },
        { ZoneStateForgetting::AtDetach, false, false },
    };
    for (const Case& test : cases)
    {
        SCOPED_TRACE(test.Lifetime.has_value() ? static_cast<int>(*test.Lifetime) : -1);
        ManorWorld world(test.Lifetime);
        world.Import(kRoom);
        world.Import(kHall);
        world.Push(kHall, kInTheHall);
        world.Detach(kHall);
        world.Detach(kRoom);
        world.Import(kRoom);
        world.Import(kHall);
        EXPECT_EQ(world.Live(kCrate), 1u);
        EXPECT_EQ(world.In(kCrate, kHall), test.InTheHallAfterItsUnload);
        EXPECT_EQ(world.In(kCrate, kRoom), !test.InTheHallAfterItsUnload);
        if (!test.InTheHallAfterItsUnload)
        {
            EXPECT_TRUE(Near(world.WhereIs(kCrate), kAuthoredSpot)) << "made afresh where the room put it";
        }
        world.Capture(kRoom);
        world.Capture(kHall);

        ManorWorld fresh(test.Lifetime);
        fresh.Store().Install(world.Store().ExportDurable());
        fresh.Import(kRoom);
        fresh.Import(kHall);
        EXPECT_EQ(fresh.Live(kCrate), 1u);
        EXPECT_EQ(fresh.In(kCrate, kHall), test.InTheHallAfterARestore);
    }
}

TEST(ZoneMovedWithoutLevelState, AGameThatKeepsNoLevelStateMakesAMovedCrateAtHomeAgainOnceTheHallForgetsIt)
{
    ManorWorld world(ZoneStateForgetting::Never, false);
    world.Import(kRoom);
    world.Import(kHall);
    world.Push(kHall, kInTheHall);
    world.Detach(kRoom);
    world.Import(kRoom);
    EXPECT_EQ(world.Live(kCrate), 1u) << "the room's pointer holds while the hall has the crate";
    EXPECT_TRUE(world.In(kCrate, kHall));
    EXPECT_TRUE(world.ListsOf(kRoom).empty()) << "a save holds no pointer, since no member is written";

    world.Detach(kHall);
    EXPECT_FALSE(world.Store().MovedHolderOf(world.Scope(kRoom), kCrate).IsValid());
    world.Detach(kRoom);
    world.Import(kRoom);
    world.Import(kHall);
    EXPECT_EQ(world.Live(kCrate), 1u);
    EXPECT_TRUE(world.In(kCrate, kRoom));
    EXPECT_TRUE(Near(world.WhereIs(kCrate), kAuthoredSpot));
}

TEST_F(ZoneMovedEntity, ForgettingTheLevelForgetsWhereItsCrateWent)
{
    Import(kRoom);
    Import(kHall);
    Push(kHall, kInTheHall);
    Detach(kHall);
    Detach(kRoom);
    Store().ForgetLevel(kLevel);

    Import(kRoom);
    Import(kHall);
    EXPECT_EQ(Live(kCrate), 1u);
    EXPECT_TRUE(In(kCrate, kRoom));
    EXPECT_TRUE(Near(WhereIs(kCrate), kAuthoredSpot));
}

TEST_F(ZoneMovedEntity, AMovedMemberItsRoomDoesNotPointAtIsDroppedAndReported)
{
    JsonValue::Object member;
    member.emplace_back("origin", JsonValue(ZoneIdToString(kRoom)));
    member.emplace_back("place", ToJson(Transform3f::Translation(kInTheHall)));
    member.emplace_back("record", JsonValue(JsonValue::Object{}));
    const GainedZoneMember stray{ std::string(kMovedGainedForm),
                                  EncodeGainedMember({ kCrate, JsonValue(std::move(member)) }) };
    const ZoneStateList list{ std::string(kGainedZoneList), kZoneListVersion, EncodeGainedList(std::span(&stray, 1)) };
    Store().Install(std::vector{ DurableLevelState{
        kLevel, { DurableZoneState{ kHall, EncodeZoneLists(std::span(&list, 1)), nullptr } } } });
    Import(kHall);
    EXPECT_EQ(Live(kCrate), 0u);
    EXPECT_EQ(Log.Count(LogLevel::Error, PersistentEntityIdToString(kCrate)), 1u);
    EXPECT_TRUE(Store().GainedOf(Scope(kHall)).empty());
    Import(kRoom);
    EXPECT_TRUE(In(kCrate, kRoom));
}

// The hall's record of the crate no longer reads, so the hall cannot make it. Its room stops pointing at the
// hall, and makes the crate at home, rather than both skipping it for good.
TEST_F(ZoneMovedEntity, AMovedMemberWhoseRecordDoesNotReadIsMadeAtHomeAgain)
{
    JsonValue::Object record;
    record.emplace_back("NoSuchComponent", JsonValue(JsonValue::Object{}));
    JsonValue::Object member;
    member.emplace_back("origin", JsonValue(ZoneIdToString(kRoom)));
    member.emplace_back("place", ToJson(Transform3f::Translation(kInTheHall)));
    member.emplace_back("record", JsonValue(std::move(record)));
    const GainedZoneMember unreadable{ std::string(kMovedGainedForm),
                                       EncodeGainedMember({ kCrate, JsonValue(std::move(member)) }) };
    const ZoneStateList gained{ std::string(kGainedZoneList), kZoneListVersion,
                                EncodeGainedList(std::span(&unreadable, 1)) };
    const MovedZonePointer pointer{ kCrate, kHall };
    const ZoneStateList moved{ std::string(kMovedZoneList), kZoneListVersion, EncodeMovedList(std::span(&pointer, 1)) };
    Store().Install(std::vector{ DurableLevelState{
        kLevel, { DurableZoneState{ kHall, EncodeZoneLists(std::span(&gained, 1)), nullptr },
                  DurableZoneState{ kRoom, EncodeZoneLists(std::span(&moved, 1)), nullptr } } } });
    ASSERT_EQ(Store().MovedHolderOf(Scope(kRoom), kCrate), kHall);

    Import(kHall);
    EXPECT_EQ(Live(kCrate), 0u);
    EXPECT_FALSE(Store().MovedHolderOf(Scope(kRoom), kCrate).IsValid()) << "the room still points at the hall";
    Import(kRoom);
    EXPECT_TRUE(In(kCrate, kRoom)) << "the crate is made nowhere";
    EXPECT_EQ(Live(kCrate), 1u);
}

// An import that is cancelled before it is published made the crate the hall holds, then lost it with its
// partition. The store keeps nothing of that residency: no authored set and no member made.
TEST_F(ZoneMovedEntity, ACancelledImportLeavesNothingOfItsResidencyInTheStore)
{
    Import(kRoom);
    Import(kHall);
    Push(kHall, kInTheHall);
    Detach(kHall);
    ZoneImportError error;
    ASSERT_TRUE(ImportZonePackageHidden(Runtime, Schema, kHall, Package(kHall, CrateLifetime), Serializers, Context,
                                        &error, Scope(kHall)))
        << error.Message;
    ASSERT_TRUE(Store().MovedMemberOf(Scope(kHall), kCrate).has_value());
    ASSERT_TRUE(Runtime.CancelZoneImport(kHall));

    EXPECT_FALSE(Store().MovedMemberOf(Scope(kHall), kCrate).has_value()) << "the hall still holds a crate it lost";
    EXPECT_FALSE(Store().IsAuthoredBy(Scope(kHall), PersistentEntityId{ kBench.Value + kHall.Value }));
    EXPECT_NE(Store().GainedMemberOf(Scope(kHall), kCrate), nullptr) << "the crate's record went with the import";
    Import(kHall);
    EXPECT_EQ(Live(kCrate), 1u);
    EXPECT_TRUE(In(kCrate, kHall));
}

// Carried into the persistent partition, as an attachment to a body carries it, the crate is held by the
// world scene: the room points there, a save keeps it, and a restore makes it once, where it was carried.
TEST_F(ZoneMovedEntity, ACrateCarriedIntoThePersistentPartitionSurvivesARestore)
{
    const ZoneStateScope worldScene = Scope(kWorldSceneZone);
    Runtime.SetPersistentStateScope(worldScene);
    Import(kRoom);
    ASSERT_TRUE(Runtime.MoveEntityToPersistent(Resolve(kCrate)));
    EXPECT_EQ(Store().MovedHolderOf(Scope(kRoom), kCrate), kWorldSceneZone);
    Capture(kRoom);
    CaptureZoneState(Entities(), worldScene, IdentifiedEntitiesIn(Entities(), PersistentStoragePartition),
                     ZoneCapture::Live);

    ManorWorld fresh;
    fresh.Runtime.SetPersistentStateScope(worldScene);
    fresh.Store().Install(Store().ExportDurable());
    ZoneImportError error;
    ASSERT_TRUE(ImportPackageIntoPartition(fresh.Entities(), fresh.Schema, EntityBuildPackage{}, PersistentStoragePartition,
                                           worldScene, fresh.Serializers, fresh.Context, &error))
        << error.Message;
    fresh.Import(kRoom);
    EXPECT_EQ(fresh.Live(kCrate), 1u) << "the crate was lost, or made twice";
    const EntityId crate = fresh.Resolve(kCrate);
    ASSERT_TRUE(crate.IsValid());
    EXPECT_EQ(fresh.Entities().GetEntityPartition(crate), PersistentStoragePartition);
}

TEST_F(ZoneMovedEntity, AClientRecordsNoTransfer)
{
    Import(kRoom);
    Import(kHall);
    Entities().SetResource(SimulationAuthority{ .Authoritative = false, .TickOffset = 0 });
    Push(kHall, kInTheHall);
    EXPECT_FALSE(Store().MovedHolderOf(Scope(kRoom), kCrate).IsValid());
    EXPECT_FALSE(Store().MovedMemberOf(Scope(kHall), kCrate).has_value());
}

// Hunting moves these same records while their zones are away: docs/zone/hunting.md.
namespace
{
    const PersistentEntityId kHallBench{ kBench.Value + kHall.Value };

    // The member as a hop rewrites it: the same record, standing somewhere else.
    GainedZoneMember Standing(const GainedEntityState& member, Vec3d at)
    {
        std::optional<GainedZoneMember> standing = WithGainedMemberPlace(member.Member, Transform3f::Translation(at), {});
        EXPECT_TRUE(standing.has_value());
        return standing.value_or(member.Member);
    }
}

TEST(ZoneGainedMembers, EachFormsPlaceIsReadAndChangedThroughItsCodecAloneAndAMovedMemberKeepsItsParts)
{
    MovedGainedMember moved;
    moved.Id = kCrate;
    moved.Origin = kRoom;
    moved.Parent = kLid;
    moved.Place = Transform3f::Translation(Vec3d{ 1.0, 2.0, 3.0 });
    moved.Record = JsonValue(JsonValue::Object{});
    const GainedZoneMember encoded = EncodeMovedGainedMember(moved);
    const std::optional<MovedGainedMember> decoded = DecodeMovedGainedMember(encoded.Payload);
    ASSERT_TRUE(decoded.has_value());
    EXPECT_EQ(decoded->Origin, kRoom);
    EXPECT_EQ(decoded->Parent, kLid);
    const std::optional<GainedZoneMember> elsewhere = WithGainedMemberPlace(encoded, Transform3f::Translation(Vec3d{ 9.0, 0.0, 0.0 }), {});
    ASSERT_TRUE(elsewhere.has_value());
    EXPECT_TRUE(Near(GainedMemberPlace(*elsewhere, {}).value_or(Transform3f::Identity()).Position, Vec3d{ 9.0, 0.0, 0.0 }));
    EXPECT_EQ(DecodeMovedGainedMember(elsewhere->Payload)->Origin, kRoom) << "moving the place lost the origin";

    const GainedZoneMember source = EncodeSourceGainedMember(
        SourceGainedMember{ PersistentEntityId{ 0x51 }, AssetId{ 0xabc }, Transform3f::Translation(Vec3d{ 4.0, 0.0, 0.0 }),
                            JsonValue(JsonValue::Object{}) });
    EXPECT_TRUE(Near(GainedMemberPlace(source, {}).value_or(Transform3f::Identity()).Position, Vec3d{ 4.0, 0.0, 0.0 }));
    EXPECT_EQ(DecodeSourceGainedMember(source.Payload)->Source, AssetId{ 0xabc });
    EXPECT_FALSE(GainedMemberPlace(GainedZoneMember{ std::string(kWholeGainedForm), source.Payload }, {}).has_value())
        << "a whole member's place is under its transform's key, and none was given";
}

// Replication is marked at run time, so it is not a saved component: the moved form says it beside the record.
TEST(ZoneGainedMembers, AMovedMemberSaysItReplicatedBesideItsRecordAndSaysNothingOtherwise)
{
    MovedGainedMember moved;
    moved.Id = kCrate;
    moved.Origin = kRoom;
    moved.Record = JsonValue(JsonValue::Object{});
    const GainedZoneMember plain = EncodeMovedGainedMember(moved);
    moved.Replicated = true;
    const GainedZoneMember replicated = EncodeMovedGainedMember(moved);

    EXPECT_FALSE(DecodeMovedGainedMember(plain.Payload)->Replicated);
    EXPECT_TRUE(DecodeMovedGainedMember(replicated.Payload)->Replicated);
    EXPECT_GT(replicated.Payload.size(), plain.Payload.size());
    EXPECT_EQ(DecodeGainedMember(plain.Payload)->Value.Find("replicated"), nullptr)
        << "a member that did not replicate pays for saying so";
}

TEST(ZoneGainedMembers, AMemberFromItsSourceSaysOnlyWhenItIsStillToBeMadeWhoAskedAndThatItReplicates)
{
    SourceGainedMember member{ .Id = kCrate, .Source = AssetId{ 0xabc }, .Patch = JsonValue(JsonValue::Object{}) };
    const GainedZoneMember plain = EncodeSourceGainedMember(member);
    for (const char* key : { "new", "asked_at_entity", "replicated" })
        EXPECT_EQ(DecodeGainedMember(plain.Payload)->Value.Find(key), nullptr) << key;
    EXPECT_FALSE(DecodeSourceGainedMember(plain.Payload)->New);
    EXPECT_FALSE(DecodeSourceGainedMember(plain.Payload)->Replicated);

    member.New = true;
    member.AskedAtEntity = kLid;
    member.Replicated = true;
    const std::optional<SourceGainedMember> read = DecodeSourceGainedMember(EncodeSourceGainedMember(member).Payload);
    ASSERT_TRUE(read.has_value());
    EXPECT_TRUE(read->New);
    EXPECT_EQ(read->AskedAtEntity, kLid);
    EXPECT_TRUE(read->Replicated);

    ZoneListEntity malformed = *DecodeGainedMember(plain.Payload);
    malformed.Value.AsObject().emplace_back("asked_at_entity", JsonValue(true));
    EXPECT_FALSE(DecodeSourceGainedMember(EncodeGainedMember(malformed)).has_value());
}

TEST(ZoneMovedWithoutLevelState, AMemberMovedBetweenAbsentZonesPointsFromItsOriginForTheSessionAlone)
{
    ManorWorld world(ZoneStateForgetting::Never, false);
    MovedGainedMember crate;
    crate.Id = kCrate;
    crate.Origin = kRoom;
    crate.Place = Transform3f::Translation(kInTheHall);
    crate.Record = JsonValue(JsonValue::Object{});
    world.Store().RecordGained(world.Scope(kGate),
                               { GainedEntityState{ kCrate, ZoneStateForgetting::Never, EncodeMovedGainedMember(crate) } });

    ASSERT_TRUE(world.Store().MoveMember(world.Scope(kGate), world.Scope(kHall), kCrate,
                                         world.Store().GainedMemberOf(world.Scope(kGate), kCrate)->Member));

    EXPECT_EQ(world.Store().MovedHolderOf(world.Scope(kRoom), kCrate), kHall);
    const std::vector<std::string> lists = world.ListsOf(kRoom);
    EXPECT_EQ(std::ranges::count(lists, std::string(kMovedZoneList)), 0)
        << "a save holds the room's pointer though the game keeps no level state";
}

TEST(ZoneHuntingLists, AHuntIsItsIdTheDockAheadTheTimeLeftItsSpeedItsLiftItsProfileItsQuarryWhereItStandsAndWhetherItReplicated)
{
    const std::vector<HuntingZoneEntry> hunts{
        { kCrate, DockId{ 0x101 }, 2.5f, 4.0f, 0.9f, "navigation.profile.large", kLid, Vec3d{ 1.0f, 2.0f, 3.0f }, true },
        { kLid, DockId{}, 0.0f, 1.0f, 0.0f, "", kCrate, Vec3d{ -4.0f, 0.0f, 0.5f }, false } };
    const std::vector<std::byte> payload = EncodeHuntingList(hunts);
    EXPECT_EQ(DecodeHuntingList(payload), hunts);
    std::vector<std::byte> cut = payload;
    cut.pop_back();
    EXPECT_FALSE(DecodeHuntingList(cut).has_value());
    EXPECT_TRUE(IsKnownZoneList(kHuntingZoneList));
}

TEST_F(ZoneMovedEntity, AnEntityHeldAtHomeIsWrittenAsItsZonesMemberAndMadeFromItWhenTheZoneReturns)
{
    Import(kHall);
    Entities().TryGet<LocalTransform>(Resolve(kHallBench))->Value = Transform3f::Translation(kInTheHall);
    Store().HoldAtHome(Scope(kHall), kHallBench);
    Detach(kHall);
    EXPECT_EQ(Store().MovedHolderOf(Scope(kHall), kHallBench), kHall);
    const GainedEntityState* member = Store().GainedMemberOf(Scope(kHall), kHallBench);
    ASSERT_NE(member, nullptr) << "a hunter at home leaves no record that can travel";
    EXPECT_EQ(member->Member.Form, kMovedGainedForm);
    EXPECT_FALSE(Store().IsRecordedDestroyed(Scope(kHall), kHallBench));

    Import(kHall);
    EXPECT_EQ(Live(kHallBench), 1u);
    EXPECT_TRUE(In(kHallBench, kHall));
    EXPECT_TRUE(Near(WhereIs(kHallBench), kInTheHall));
    EXPECT_TRUE(Log.Errors().empty());
}

TEST_F(ZoneMovedEntity, AMemberMovedBetweenTwoAbsentZonesIsMadeOnlyByTheZoneItReachedAtThePlaceItReached)
{
    Import(kHall);
    Store().HoldAtHome(Scope(kHall), kHallBench);
    Detach(kHall);
    const Vec3d atTheGate{ 17.0, 0.0, -1.0 };
    ASSERT_TRUE(Store().MoveMember(Scope(kHall), Scope(kGate), kHallBench,
                                   Standing(*Store().GainedMemberOf(Scope(kHall), kHallBench), atTheGate)));
    EXPECT_EQ(Store().MovedHolderOf(Scope(kHall), kHallBench), kGate) << "the pointer moved without the hall loading";
    EXPECT_EQ(Store().GainedMemberOf(Scope(kHall), kHallBench), nullptr);
    EXPECT_FALSE(Store().MoveMember(Scope(kHall), Scope(kGate), kHallBench, GainedZoneMember{}))
        << "the hall holds nothing to move any more";

    Import(kHall);
    EXPECT_EQ(Live(kHallBench), 0u) << "the hall made a bench the gate holds";
    Import(kGate);
    EXPECT_EQ(Live(kHallBench), 1u);
    EXPECT_TRUE(In(kHallBench, kGate));
    EXPECT_TRUE(Near(WhereIs(kHallBench), atTheGate));
    EXPECT_TRUE(Log.Errors().empty());
}

TEST_F(ZoneMovedEntity, ANeverForgottenHuntIsSavedWithItsHolderAndAnAtRestoreOneIsNot)
{
    const HuntingZoneEntry kept{ kHallBench, DockId{ 0x101 }, 1.5f, 3.0f, 0.9f, "", kCrate, Vec3d{ 2.0f, 0.0f, 1.0f } };
    const HuntingZoneEntry passing{ kCrate, DockId{}, 0.0f, 3.0f, 0.0f, "", kHallBench, Vec3d{} };
    Store().RecordHunt(Scope(kGate), kept, ZoneStateForgetting::Never);
    Store().RecordHunt(Scope(kHall), passing, ZoneStateForgetting::AtRestore);
    const ZoneStateLevelId level = Scope(kGate).Level;
    EXPECT_EQ(Store().HuntsOf(level).size(), 2u);
    EXPECT_EQ(ListsOf(kGate), std::vector<std::string>{ std::string(kHuntingZoneList) });
    EXPECT_TRUE(ListsOf(kHall).empty());

    ManorWorld fresh;
    fresh.Store().Install(Store().ExportDurable());
    const std::vector<std::pair<ZoneStateScope, HuntingZoneEntry>> resumed =
        fresh.Store().HuntsOf(fresh.Scope(kGate).Level);
    ASSERT_EQ(resumed.size(), 1u);
    EXPECT_EQ(resumed.front().first, fresh.Scope(kGate));
    EXPECT_EQ(resumed.front().second, kept);

    fresh.Store().ForgetHunt(fresh.Scope(kGate), kHallBench);
    EXPECT_TRUE(fresh.Store().HuntsOf(fresh.Scope(kGate).Level).empty());
    EXPECT_TRUE(fresh.ListsOf(kGate).empty());
}

TEST_F(ZoneMovedEntity, ACrateAndItsLidHeldAtHomeMoveTogetherAndTheZoneTheyReachMakesTheLidOnTheCrate)
{
    Import(kRoom);
    Store().HoldAtHome(Scope(kRoom), kCrate);
    Store().HoldAtHome(Scope(kRoom), kLid);
    Detach(kRoom);
    for (const PersistentEntityId id : { kCrate, kLid })
    {
        const GainedEntityState* member = Store().GainedMemberOf(Scope(kRoom), id);
        ASSERT_NE(member, nullptr);
        ASSERT_TRUE(Store().MoveMember(Scope(kRoom), Scope(kGate), id, member->Member));
    }

    Import(kRoom);
    EXPECT_EQ(Live(kLid), 0u) << "the room made a lid the gate holds";
    Import(kGate);
    ASSERT_TRUE(In(kLid, kGate));
    const Parent* parent = Entities().TryGet<Parent>(Resolve(kLid));
    ASSERT_NE(parent, nullptr) << "the lid arrived off its crate";
    EXPECT_EQ(parent->Entity, Resolve(kCrate));
    EXPECT_TRUE(Log.Errors().empty());
}
