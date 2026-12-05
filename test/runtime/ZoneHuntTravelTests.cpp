#include <core/logging/ILogSink.h>
#include <core/logging/Logger.h>
#include <core/logging/LoggingProvider.h>
#include <core/serialization/Serialize.h>
#include <ecs/WorldComponentSchema.h>
#include <math/MathSchemas.h>
#include <movement/components/MovementTuning.h>
#include <navigation/NavAgent.h>
#include <perception/ObservationMemory.h>
#include <perception/ObservationMemorySystem.h>
#include <world/ComponentRegistrar.h>
#include <world/RuntimeComponentSchema.h>
#include <world/RuntimeWorld.h>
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
#include <zone/ZoneStateStore.h>
#include <zone_rules/EngineZoneRules.h>

#include "FollowedFocus.h"
#include "ZoneDockFixture.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <vector>

//=============================================================================
// Hunts on one machine: a room, a hall and a gate in a line, a hunter authored
// in the room, and a quarry the hunt finds by its identity
// (docs/zone/hunting.md).
//=============================================================================

namespace
{
    constexpr ZoneId kRoom{ 0x71 };
    constexpr ZoneId kHall{ 0x72 };
    constexpr ZoneId kGate{ 0x73 };
    const LevelReference kLevel{ .Kind = LevelKind::World, .Name = "manor" };
    constexpr PersistentEntityId kHunter{ 0xBA };
    constexpr PersistentEntityId kPlayer{ 0x9001 };
    constexpr ZoneParticipation kThinking{ .Visible = true, .Physics = true, .Logic = true, .Audio = true };
    constexpr ZoneParticipation kStill{ .Visible = true, .Physics = true, .Logic = false, .Audio = false };
    constexpr FocusSourceId kFirstPeer{ 0x8000'0005u };
    constexpr FocusSourceId kSecondPeer{ 0x8000'0009u };
    constexpr float kSpeed = 8.0f;

    struct Lines final : ILogSink
    {
        void Write(LogLevel, std::string_view, std::string_view message) override { All.emplace_back(message); }

        [[nodiscard]] std::size_t Mentioning(std::string_view a, std::string_view b) const
        {
            return static_cast<std::size_t>(std::ranges::count_if(All, [&](const std::string& line) {
                return line.find(a) != std::string::npos && line.find(b) != std::string::npos;
            }));
        }

        std::vector<std::string> All;
    };

    WorldComponentSchema SchemaWith(ComponentSerializerRegistry& serializers)
    {
        WorldComponentSchema schema;
        ComponentRegistrar registrar(&schema, &serializers, nullptr);
        RegisterEngineComponents(registrar);
        schema.Seal();
        return schema;
    }

    Transform3f At(Vec3d position)
    {
        Transform3f transform = Transform3f::Identity();
        transform.Position = position;
        return transform;
    }

    EntityBuildPackage Package(ZoneId zone)
    {
        EntityBuildPackage package;
        if (zone != kRoom)
            return package;
        const PackageEntityId hunter = package.CreateEntity();
        EXPECT_TRUE(package.AddComponent<PersistentIdComponent>(hunter, { kHunter }));
        EXPECT_TRUE(package.SetPersistentId(hunter, kHunter));
        JsonValue::Object local;
        local.emplace_back("local", ToJson(At(Vec3d{ 1.0f, 0.0f, 1.0f })));
        EXPECT_TRUE(package.SetSerializedComponent(hunter, ResolveComponentTypeId<LocalTransform>(),
                                                   JsonValue(std::move(local))));
        return package;
    }

    WorldPartitionManifest Manor()
    {
        WorldPartitionManifest manifest;
        manifest.Name = "manor";
        manifest.Graphs.push_back(GraphRecord{ .Id = GraphId{ 0x60 }, .Name = "manor" });
        for (const ZoneId zone : { kRoom, kHall, kGate })
        {
            const float west = 10.0f * static_cast<float>(zone.Value - kRoom.Value) - 4.0f;
            ZoneHeader header;
            header.Id = zone;
            header.Graph = GraphId{ 0x60 };
            header.Name = ZoneIdToString(zone);
            header.SceneRef = "levels/" + header.Name + ".sscene";
            header.CookedSceneRef = "levels/" + header.Name + ".smap";
            header.CookedContentHash = zone.Value;
            header.Bounds = Aabb3d(Vec3d{ west, 0.0f, -6.0f }, Vec3d{ west + 10.0f, 4.0f, 6.0f });
            manifest.Zones.push_back(std::move(header));
        }
        manifest.StartZone = kRoom;
        AddFixtureDockPair(manifest, 0x7172, kRoom, kHall, Vec3d{ 6.0f, 1.0f, 0.0f });
        AddFixtureDockPair(manifest, 0x7273, kHall, kGate, Vec3d{ 16.0f, 1.0f, 0.0f });
        return manifest;
    }

    std::optional<EntityId> FirstSubject(const World&, EntityId, std::span<const EntityId> subjects)
    {
        return subjects.empty() ? EntityId{} : subjects.front();
    }

    std::optional<EntityId> ThePlayer(const World& world, EntityId, std::span<const EntityId> subjects)
    {
        for (const EntityId subject : subjects)
            if (const PersistentIdComponent* id = world.TryGet<PersistentIdComponent>(subject); id != nullptr && id->Id == kPlayer)
                return subject;
        return EntityId{};
    }

    bool Told = false;
    bool TellNobody(World&, EntityId, EntityId)
    {
        Told = true;
        return true;
    }

    class ZoneHuntTravelTest : public ::testing::Test
    {
    protected:
        ZoneHuntTravelTest()
            : Log(Logging.AddSink<Lines>())
            , Context(Logging)
            , Schema(SchemaWith(Serializers))
            , Runtime(Schema)
            , Partition([](const ZoneHeader&) { return ZoneLoadRecipe{}; }, WorldPartitionStreamingConfig{})
            , Logs(Logging.GetLogger<ZoneHuntTravel>())
        {
            World& world = Entities();
            world.SetResource(ZoneStateSerialization{ .Serializers = &Serializers, .Context = &Context });
            Store().KeepLevelState(true);
            RegisterEngineZoneRules(world);
            std::string error;
            EXPECT_TRUE(Partition.LoadManifest(Manor(), &error)) << error;
        }

        World& Entities() { return Runtime.Entities(); }
        ZoneStateStore& Store() { return Entities().GetResource<ZoneStateStore>(); }
        ZoneStateScope Scope(ZoneId zone) { return Store().Scope(kLevel, zone); }
        ZoneHuntTravel& Travel() { return EnsureZoneHuntTravel(Entities()); }

        EntityId Resolve(PersistentEntityId id)
        {
            const EntityId entity = Entities().GetResource<PersistentEntityIndex>().TryResolve(id);
            return Entities().IsAlive(entity) ? entity : EntityId{};
        }

        void Finish()
        {
            Runtime.FlushLifecycleRequests();
            (void)Runtime.BeginResidencyProcessing();
            Runtime.FinalizeResidencyProcessing();
        }

        void Import(ZoneId zone, ZoneParticipation participation)
        {
            ZoneImportError error;
            ASSERT_TRUE(ImportZonePackage(Runtime, Schema, zone, Package(zone), Serializers, Context, participation,
                                          &error, Scope(zone)))
                << error.Message;
            Finish();
        }

        // The world scene's scope, as a world with a scene has.
        void HaveAWorldScene() { Runtime.SetPersistentStateScope(Scope(kWorldSceneZone)); }

        EntityId Body(PersistentEntityId id, FocusSourceId source, ZoneId standingIn)
        {
            const EntityId body = Entities().CreateEntity();
            Entities().AddComponent<PersistentIdComponent>(body, { id });
            Entities().AddComponent<LocalTransform>(body, LocalTransform{ At(Vec3d{ 20.0f, 0.0f, 0.0f }) });
            Entities().AddComponent<WorldTransform>(body, WorldTransform{ At(Vec3d{ 20.0f, 0.0f, 0.0f }) });
            Partition.SetFocus(source, standingIn);
            Followed.Follow(source, body);
            return body;
        }

        EntityId MakeHunter(float speed)
        {
            const EntityId hunter = Resolve(kHunter);
            Entities().AddComponent<ZoneHunt>(hunter, ZoneHunt{ speed });
            Entities().AddComponent<ObservationMemory>(hunter, ObservationMemory{});
            NavAgent agent;
            agent.Profile = "navigation.profile.humanoid";
            Entities().AddComponent<NavAgent>(hunter, agent);
            return hunter;
        }

        void Unload(ZoneId zone)
        {
            ASSERT_TRUE(Runtime.RequestDetach(zone));
            Runtime.FlushLifecycleRequests();
            Travel().Start(Runtime, Partition, Runtime.BeginResidencyProcessing(), &Logs);
            Runtime.FinalizeResidencyProcessing();
        }

        void Frames(int count)
        {
            for (int frame = 0; frame < count; ++frame)
                Travel().Advance(Runtime, Partition, ++Tick, 1.0 / 60.0, &Logs);
        }

        bool In(EntityId entity, ZoneId zone) { return entity.IsValid() && Runtime.ZoneOf(entity) == zone; }

        LoggingProvider Logging;
        Lines& Log;
        ComponentSerializerRegistry Serializers;
        SceneSerializationContext Context;
        WorldComponentSchema Schema;
        RuntimeWorld Runtime;
        WorldPartitionRuntime Partition;
        FollowedFocus Followed{ Runtime.Entities(), Partition };
        const Logger& Logs;
        std::uint64_t Tick = 0;
    };
}

TEST_F(ZoneHuntTravelTest, AHunterMadeInAZoneThatDoesNotThinkGoesOnToTheZoneThatDoesAndIsToldWhomItHunts)
{
    HaveAWorldScene();
    Import(kRoom, kThinking);
    Import(kHall, kStill);
    Import(kGate, kThinking);
    const EntityId player = Body(kPlayer, kPrimaryFocusSource, kGate);
    EnsureZoneRules(Entities()).HuntQuarry.Register(&FirstSubject);
    (void)MakeHunter(kSpeed);
    Unload(kRoom);
    ASSERT_EQ(Travel().Counts().Started, 1u);

    Frames(600);
    const EntityId hunter = Resolve(kHunter);
    ASSERT_TRUE(hunter.IsValid()) << "the hunter was never made";
    EXPECT_TRUE(In(hunter, kGate)) << "the hunter stopped in the hall, which does not think";
    EXPECT_GT(Entities().TryGet<WorldTransform>(hunter)->Value.Position.X, 16.0f);
    EXPECT_TRUE(Store().HuntsOf(Scope(kGate).Level).empty()) << "the hunt did not end where its hunter thinks";
    const ObservationMemory* memory = Entities().TryGet<ObservationMemory>(hunter);
    ASSERT_NE(memory, nullptr);
    EXPECT_NE(FindRemembered(*memory, player), nullptr) << "the hunter arrived not knowing whom it hunts";
    const NavAgentRequest* order = Entities().TryGet<NavAgentRequest>(hunter);
    ASSERT_NE(order, nullptr);
    EXPECT_EQ(order->Kind, NavDestinationKind::Entity);
    EXPECT_EQ(order->Target, player) << "nothing sent the hunter after its quarry";
}

TEST_F(ZoneHuntTravelTest, AHunterMadeInAZoneThatThinksIsSentAfterItsQuarryAndHuntsAgainWhenThatZoneUnloads)
{
    HaveAWorldScene();
    Import(kRoom, kThinking);
    Import(kHall, kThinking);
    const EntityId player = Body(kPlayer, kPrimaryFocusSource, kGate);
    const EntityId hunter = MakeHunter(kSpeed);
    ObservationMemory& memory = *Entities().TryGet<ObservationMemory>(hunter);
    RememberObservation(Entities(), memory, Observation{ .Observer = hunter, .Sense = {}, .Subject = player, .Position = {} });
    Unload(kRoom);
    ASSERT_EQ(Travel().Counts().Started, 1u) << "the engine's quarry rule did not read what the hunter remembers";

    Frames(240);
    ASSERT_TRUE(In(Resolve(kHunter), kHall));
    Unload(kHall);
    EXPECT_EQ(Travel().Counts().Started, 2u)
        << "the hunter made from its record had forgotten its quarry, so it never hunted again";
}

TEST_F(ZoneHuntTravelTest, AGamesHandOffRuleReplacesTheEnginesTelling)
{
    HaveAWorldScene();
    Import(kRoom, kThinking);
    Import(kHall, kThinking);
    (void)Body(kPlayer, kPrimaryFocusSource, kGate);
    EnsureZoneRules(Entities()).HuntQuarry.Register(&FirstSubject);
    EnsureZoneRules(Entities()).HuntHandOff.Register(&TellNobody);
    Told = false;
    (void)MakeHunter(kSpeed);
    Unload(kRoom);

    Frames(240);
    const EntityId hunter = Resolve(kHunter);
    ASSERT_TRUE(In(hunter, kHall));
    EXPECT_TRUE(Told);
    EXPECT_EQ(Entities().TryGet<NavAgentRequest>(hunter)->Kind, NavDestinationKind::None)
        << "the engine's telling ran after the game's rule had acted";
}

TEST_F(ZoneHuntTravelTest, AHuntFindsItsQuarryByIdentityWhenItComesBackFollowedByAnotherFocus)
{
    HaveAWorldScene();
    Import(kRoom, kThinking);
    Import(kGate, kThinking);
    const EntityId first = Body(kPlayer, kFirstPeer, kGate);
    EnsureZoneRules(Entities()).HuntQuarry.Register(&ThePlayer);
    (void)MakeHunter(kSpeed);
    Unload(kRoom);
    ASSERT_EQ(Travel().Counts().Started, 1u);

    Entities().DestroyEntity(first);
    Partition.RemoveFocusSource(kFirstPeer);
    (void)Body(kPlayer, kSecondPeer, kGate);
    Frames(600);
    EXPECT_GE(Travel().Counts().Hops, 2u) << "the hunt lost its quarry when another focus came to follow it";
    EXPECT_TRUE(In(Resolve(kHunter), kGate));
}

TEST_F(ZoneHuntTravelTest, AHuntWhoseQuarryIsGoneEndsAndSaysSo)
{
    HaveAWorldScene();
    Import(kRoom, kThinking);
    const EntityId first = Body(kPlayer, kFirstPeer, kGate);
    (void)Body(PersistentEntityId{ 0x9002 }, kPrimaryFocusSource, kGate);
    EnsureZoneRules(Entities()).HuntQuarry.Register(&ThePlayer);
    (void)MakeHunter(kSpeed);
    Unload(kRoom);
    ASSERT_EQ(Travel().Counts().Started, 1u);

    Entities().DestroyEntity(first);
    Partition.RemoveFocusSource(kFirstPeer);
    Frames(2);
    EXPECT_TRUE(Store().HuntsOf(Scope(kRoom).Level).empty()) << "a hunt went on after a quarry no one follows";
    EXPECT_EQ(Log.Mentioning(PersistentEntityIdToString(kPlayer), "is gone"), 1u);
    EXPECT_EQ(Store().MovedHolderOf(Scope(kRoom), kHunter), kRoom) << "the hunter's record left with the hunt";
}

TEST_F(ZoneHuntTravelTest, AHuntWaitsForAQuarryWhileNoFocusHasASubject)
{
    HaveAWorldScene();
    Import(kRoom, kThinking);
    const EntityId player = Body(kPlayer, kPrimaryFocusSource, kGate);
    EnsureZoneRules(Entities()).HuntQuarry.Register(&FirstSubject);
    (void)MakeHunter(kSpeed);
    Unload(kRoom);
    Entities().DestroyEntity(player);
    Frames(30);
    EXPECT_EQ(Store().HuntsOf(Scope(kRoom).Level).size(), 1u) << "a body still to spawn ended the hunt";
}

TEST_F(ZoneHuntTravelTest, AHuntAdvancesInAWorldWithoutAWorldScene)
{
    Import(kRoom, kThinking);
    Import(kHall, kThinking);
    (void)Body(kPlayer, kPrimaryFocusSource, kGate);
    EnsureZoneRules(Entities()).HuntQuarry.Register(&FirstSubject);
    (void)MakeHunter(kSpeed);
    Unload(kRoom);
    ASSERT_EQ(Travel().Counts().Started, 1u);

    Frames(240);
    EXPECT_EQ(Travel().Counts().Hops, 1u) << "the hunt never moved, since the world had no scene";
    EXPECT_TRUE(In(Resolve(kHunter), kHall));
}

TEST_F(ZoneHuntTravelTest, AHuntKeepsWhereItsHunterStoodSoItsTravelReadsNoRecord)
{
    HaveAWorldScene();
    Import(kRoom, kThinking);
    (void)Body(kPlayer, kPrimaryFocusSource, kGate);
    EnsureZoneRules(Entities()).HuntQuarry.Register(&FirstSubject);
    (void)MakeHunter(kSpeed);
    Unload(kRoom);
    const HuntingZoneEntry* hunt = Store().HuntOf(Scope(kRoom), kHunter);
    ASSERT_NE(hunt, nullptr);
    EXPECT_NEAR(hunt->Position.X, 1.0f, 1e-4f);
    EXPECT_NEAR(hunt->Position.Z, 1.0f, 1e-4f);

    Frames(2);
    hunt = Store().HuntOf(Scope(kRoom), kHunter);
    ASSERT_NE(hunt, nullptr);
    const float toTheDock = Vec3d::Distance(Vec3d{ 1.0f, 0.0f, 1.0f }, Vec3d{ 6.0f, 1.0f, 0.0f }) / kSpeed;
    EXPECT_NEAR(hunt->SecondsLeft, toTheDock - 1.0f / 60.0f, 1e-3f);
}

// The hunter's record cannot be placed beyond the dock, so it does not go; nor does what hangs off it, which
// would otherwise wait in the next zone for a hunter that never comes.
TEST_F(ZoneHuntTravelTest, AHunterThatCannotGoThroughADockKeepsItsPartyWithIt)
{
    HaveAWorldScene();
    Import(kRoom, kThinking);
    (void)Body(kPlayer, kPrimaryFocusSource, kGate);
    EnsureZoneRules(Entities()).HuntQuarry.Register(&FirstSubject);
    (void)MakeHunter(kSpeed);
    Unload(kRoom);
    ASSERT_EQ(Travel().Counts().Started, 1u);

    constexpr PersistentEntityId kPart{ PersistentEntityIdRuntimeBit | 0x5 };
    MovedGainedMember part;
    part.Id = kPart;
    part.Parent = kHunter;
    part.Record = JsonValue(JsonValue::Object{});
    const GainedZoneMember unplaced{ std::string(kWholeGainedForm),
                                     EncodeGainedMember({ kHunter, JsonValue(JsonValue::Object{}) }) };
    Store().RecordGained(Scope(kRoom), { GainedEntityState{ kHunter, ZoneStateForgetting::Never, unplaced },
                                         GainedEntityState{ kPart, ZoneStateForgetting::Never,
                                                            EncodeMovedGainedMember(part) } });
    Frames(240);

    EXPECT_EQ(Travel().Counts().Hops, 0u);
    EXPECT_NE(Store().GainedMemberOf(Scope(kRoom), kPart), nullptr) << "the hunter's part went on without it";
    EXPECT_EQ(Store().GainedMemberOf(Scope(kHall), kPart), nullptr);
}

TEST_F(ZoneHuntTravelTest, AHunterWhoseZoneHuntNamesNoSpeedTravelsAtItsOwnTopSpeed)
{
    HaveAWorldScene();
    Import(kRoom, kThinking);
    (void)Body(kPlayer, kPrimaryFocusSource, kGate);
    EnsureZoneRules(Entities()).HuntQuarry.Register(&FirstSubject);
    const EntityId hunter = MakeHunter(0.0f);
    Entities().AddComponent<ResolvedMovementTuning>(hunter, ResolvedMovementTuning{ .MaxSpeed = 6.25f });
    Unload(kRoom);
    const HuntingZoneEntry* hunt = Store().HuntOf(Scope(kRoom), kHunter);
    ASSERT_NE(hunt, nullptr) << "a hunter with no authored speed did not hunt";
    EXPECT_EQ(hunt->Speed, 6.25f);
}
