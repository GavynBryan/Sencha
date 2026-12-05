#include <gtest/gtest.h>

#include <core/json/JsonParser.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/WorldComponentSchema.h>
#include <jobs/AsyncTaskQueue.h>
#include <runtime/RuntimeFrameLoop.h>
#include <world/RuntimeWorld.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <world/serialization/SceneSerializationContext.h>
#include <zone/AsyncZoneLoader.h>
#include <zone/WorldPartitionRuntime.h>
#include <zone/ZonePlacement.h>
#include <world/relocation/Relocation.h>
#include <world/transform/TransformComponents.h>
#include <world/build/EntityBuildPackage.h>

#include "ZoneDockFixture.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace
{

// A legacy-read fixture converted to cooked dock endpoints after parsing:
// Hub <-> Hallway <-> Arena, one elevated preload priority. The recipes never
// open the cooked paths; they exist so LoadManifest accepts the manifest.
constexpr const char* kFixtureJson = R"({
  "format_version": 1,
  "name": "TraversalFixture",
  "start_zone": "00000000000000a1",
  "regions": [ { "id": "00000000000000b1", "name": "Fixture Region" } ],
  "zones": [
    { "id": "00000000000000a1", "name": "Hub", "region": "00000000000000b1",
      "scene": "levels/hub.sscene",
      "bounds": { "min": [-8, 0, -8], "max": [8, 4, 8] },
      "cooked_scene": "levels/hub.smap",
      "content_hash": "00000000000000d1" },
    { "id": "00000000000000a2", "name": "Hallway", "region": "00000000000000b1",
      "scene": "levels/hallway.sscene",
      "bounds": { "min": [9, 0, -2], "max": [20, 4, 2] },
      "cooked_scene": "levels/hallway.smap",
      "content_hash": "00000000000000d2" },
    { "id": "00000000000000a3", "name": "Arena", "region": "00000000000000b1",
      "scene": "levels/arena.sscene",
      "bounds": { "min": [21, 0, -8], "max": [40, 8, 8] },
      "cooked_scene": "levels/arena.smap",
      "content_hash": "00000000000000d3" }
  ],
  "transitions": [
    { "id": "00000000000000c1", "from": "00000000000000a1", "to": "00000000000000a2",
      "topology": "doorway" },
    { "id": "00000000000000c2", "from": "00000000000000a2", "to": "00000000000000a1",
      "topology": "doorway" },
    { "id": "00000000000000c3", "from": "00000000000000a2", "to": "00000000000000a3",
      "topology": "doorway" },
    { "id": "00000000000000c4", "from": "00000000000000a3", "to": "00000000000000a2",
      "topology": "doorway" }
  ]
})";

constexpr ZoneId kHub{ 0xa1 };
constexpr ZoneId kHallway{ 0xa2 };
constexpr ZoneId kArena{ 0xa3 };

WorldPartitionManifest FixtureManifest()
{
    const std::optional<JsonValue> json = JsonParse(kFixtureJson);
    EXPECT_TRUE(json.has_value());
    std::string error;
    const std::optional<WorldPartitionManifest> manifest =
        ReadWorldPartitionManifest(*json, &error);
    EXPECT_TRUE(manifest.has_value()) << error;
    WorldPartitionManifest cooked = *manifest;
    cooked.Transitions.clear();
    AddFixtureDockPair(cooked, 0xd1, kHub, kHallway, Vec3d{ 8.5, 2, 0 });
    AddFixtureDockPair(cooked, 0xd2, kHallway, kArena, Vec3d{ 20.5, 2, 0 });
    return cooked;
}

WorldComponentSchema EmptySchema()
{
    WorldComponentSchema schema;
    schema.Seal();
    return schema;
}

ZoneParticipation FullParticipation()
{
    return ZoneParticipation{
        .Visible = true,
        .Physics = true,
        .Logic = true,
        .Audio = true,
    };
}

struct FinalizeObservation
{
    ZoneId Zone;
    RuntimeZoneLoadState State = RuntimeZoneLoadState::Loading;
    ZoneParticipation Participation;
};

class WorldPartitionRuntimeTest : public ::testing::Test
{
protected:
    WorldPartitionRuntimeTest()
        : Tasks(0)
        , Schema(EmptySchema())
        , RuntimeWorldState(Schema)
        , SceneContext(Logging)
        , Loader(
            Tasks,
            RuntimeWorldState,
            Schema,
            Serializers,
            SceneContext,
            Runtime)
        , Partition(MakeRecipe(), WorldPartitionStreamingConfig{})
    {
    }

    ZoneLoadRecipeFn MakeRecipe()
    {
        return [this](const ZoneHeader& header)
        {
            const ZoneId zone = header.Id;
            ZoneLoadRecipe recipe;
            recipe.Build = [](EntityBuildPackage& package)
            {
                package.CreateEntity();
            };
            recipe.Finalize = [this, zone](
                RuntimeWorld&,
                RuntimeZoneRecord& record)
            {
                Finalized.push_back(FinalizeObservation{
                    .Zone = zone,
                    .State = record.State,
                    .Participation = record.Participation,
                });
                return zone != Refused;
            };
            return recipe;
        };
    }

    void LoadFixture(WorldPartitionStreamingConfig config = {})
    {
        Partition = WorldPartitionRuntime(MakeRecipe(), config);
        std::string error;
        ASSERT_TRUE(Partition.LoadManifest(FixtureManifest(), &error))
            << error;
    }

    void ProcessResidency()
    {
        (void)RuntimeWorldState.BeginResidencyProcessing();
        RuntimeWorldState.FinalizeResidencyProcessing();
    }

    void Step(double dt = 0.0)
    {
        Partition.Update(dt, Loader, RuntimeWorldState);
        RuntimeWorldState.FlushLifecycleRequests();
        Tasks.PumpWork();
        Tasks.DrainCompletions();
        RuntimeWorldState.FlushLifecycleRequests();
        ProcessResidency();
    }

    const RuntimeZoneRecord* Zone(ZoneId zone) const
    {
        return RuntimeWorldState.FindZone(zone);
    }

    LoggingProvider Logging;
    AsyncTaskQueue Tasks;
    WorldComponentSchema Schema;
    RuntimeWorld RuntimeWorldState;
    ComponentSerializerRegistry Serializers;
    SceneSerializationContext SceneContext;
    RuntimeFrameLoop Runtime;
    AsyncZoneLoader Loader;
    WorldPartitionRuntime Partition;
    std::vector<FinalizeObservation> Finalized;
    ZoneId Refused{};
};
} // namespace

TEST_F(WorldPartitionRuntimeTest, LoadManifestRefusesUncookedZones)
{
    WorldPartitionManifest manifest = FixtureManifest();
    manifest.Zones[1].CookedSceneRef.clear();

    std::string error;
    EXPECT_FALSE(Partition.LoadManifest(std::move(manifest), &error));
    EXPECT_NE(error.find("cooked"), std::string::npos);
    EXPECT_FALSE(Partition.HasManifest());
}

TEST_F(WorldPartitionRuntimeTest, LoadManifestRefusesUnmigratedLegacyTransitions)
{
    WorldPartitionManifest manifest = FixtureManifest();
    TransitionRecord dangling;
    dangling.Id = TransitionId{ 0xc9 };
    dangling.From = kHub;
    dangling.To = ZoneId{ 0xff };
    manifest.Transitions.push_back(dangling);

    std::string error;
    EXPECT_FALSE(Partition.LoadManifest(std::move(manifest), &error));
    EXPECT_NE(error.find("legacy transitions"), std::string::npos);
}

TEST_F(WorldPartitionRuntimeTest, FocusAndNeighborAttachHiddenThenConvergeParticipation)
{
    LoadFixture();
    Partition.SetFocus(kHub);

    Step();

    ASSERT_NE(Zone(kHub), nullptr);
    ASSERT_NE(Zone(kHallway), nullptr);
    EXPECT_FALSE(Zone(kHub)->Participation.Any());
    EXPECT_FALSE(Zone(kHallway)->Participation.Any());

    bool sawHallwayFinalize = false;
    for (const FinalizeObservation& observation : Finalized)
    {
        if (observation.Zone != kHallway)
            continue;
        sawHallwayFinalize = true;
        EXPECT_EQ(observation.State, RuntimeZoneLoadState::Importing);
        EXPECT_FALSE(observation.Participation.Any());
    }
    EXPECT_TRUE(sawHallwayFinalize);

    Step();

    ASSERT_NE(Zone(kHub), nullptr);
    EXPECT_EQ(Zone(kHub)->Participation, FullParticipation());

    ASSERT_NE(Zone(kHallway), nullptr);
    EXPECT_TRUE(Zone(kHallway)->Participation.Visible);
    EXPECT_TRUE(Zone(kHallway)->Participation.Physics);
    EXPECT_TRUE(Zone(kHallway)->Participation.Logic) << "a zone one hop from the focus does not think";
    EXPECT_FALSE(Zone(kHallway)->Participation.Audio);
}

TEST_F(WorldPartitionRuntimeTest, FocusChangePromotesNewFocusAndDemotesOldFocus)
{
    LoadFixture();
    Partition.SetFocus(kHub);
    Step();
    Step();

    Partition.SetFocus(kHallway);
    Step();

    ASSERT_NE(Zone(kHallway), nullptr);
    EXPECT_EQ(Zone(kHallway)->Participation, FullParticipation());
    ASSERT_NE(Zone(kHub), nullptr);
    EXPECT_TRUE(Zone(kHub)->Participation.Visible);
    EXPECT_TRUE(Zone(kHub)->Participation.Physics);
    EXPECT_TRUE(Zone(kHub)->Participation.Logic);
    EXPECT_FALSE(Zone(kHub)->Participation.Audio);
}

TEST_F(WorldPartitionRuntimeTest, DockCrossingWaitsForDestinationPhysicsResidency)
{
    LoadFixture(WorldPartitionStreamingConfig{ .HopCount = 0 });
    Partition.SetFocus(Vec3d{ 0, 1, 0 });
    Step();
    Step();

    Partition.SetFocus(Vec3d{ 10, 1, 0 });
    Step();
    EXPECT_EQ(Partition.FocusZone(), kHub);
    EXPECT_EQ(Partition.LastTraversal().Status,
              DockTraversalStatus::BlockedDestinationNotReady);
    EXPECT_LT(Partition.LastTraversal().SafeSourcePosition.X, 8.5f);
    EXPECT_EQ(Partition.LateTraversalCount(), 1u);

    Partition.PinZone(kHallway, ZoneParticipation{ .Physics = true });
    Step();
    Step();
    Partition.SetFocus(Vec3d{ 10, 1, 0 });
    Step();
    EXPECT_EQ(Partition.LastTraversal().Status, DockTraversalStatus::Crossed);
    EXPECT_EQ(Partition.FocusZone(), kHallway);
}

// A world load focuses its start zone before any pawn exists. The pawn's first
// position is placed, not swept from that zone's centre: the line from the
// Arena's centre to the Hub crosses the Arena-Hallway dock and would strand
// the focus in the Hallway.
TEST_F(WorldPartitionRuntimeTest, FirstPositionAfterAZoneFocusIsPlacedNotSwept)
{
    LoadFixture();
    Partition.SetFocus(kArena);
    Step();
    Step();
    ASSERT_TRUE(Zone(kHallway) != nullptr && Zone(kHallway)->Participation.Physics);

    Partition.SetFocus(Vec3d{ 0, 1, 0 });
    Step();
    EXPECT_EQ(Partition.FocusZone(), kHub);
    EXPECT_EQ(Partition.LastTraversal().Status, DockTraversalStatus::None);

    // From here movement is continuous and sweeps docks as usual.
    Step();
    Partition.SetFocus(Vec3d{ 10, 1, 0 });
    Step();
    EXPECT_EQ(Partition.LastTraversal().Status, DockTraversalStatus::Crossed);
    EXPECT_EQ(Partition.FocusZone(), kHallway);
}

TEST_F(WorldPartitionRuntimeTest, CrossingRecordsTraversalGraceReason)
{
    LoadFixture(WorldPartitionStreamingConfig{ .HopCount = 1, .LingerSeconds = 2.0 });
    Partition.SetFocus(Vec3d{ 0, 1, 0 });
    Step();
    Step();

    Partition.SetFocus(Vec3d{ 10, 1, 0 });
    Step(0.1);
    ASSERT_EQ(Partition.LastTraversal().Status, DockTraversalStatus::Crossed);

    const ZoneDemandRecord* source = nullptr;
    for (const ZoneDemandRecord& record : Partition.DemandRecords())
        if (record.Zone == kHub)
            source = &record;
    ASSERT_NE(source, nullptr);
    EXPECT_TRUE(std::any_of(source->Reasons.begin(), source->Reasons.end(),
                            [](const ZoneDemandReasonRecord& reason)
                            { return reason.Reason == ZoneDemandReason::TraversalGrace; }));
}

TEST_F(WorldPartitionRuntimeTest, TheZoneJustLeftThinksThroughItsGraceAndSleepsWhileItLingers)
{
    LoadFixture(WorldPartitionStreamingConfig{ .HopCount = 0, .LingerSeconds = 2.0 });
    Partition.PinZone(kHallway, ZoneParticipation{ .Physics = true });
    Partition.SetFocus(Vec3d{ 0, 1, 0 });
    Step();
    Step();

    Partition.SetFocus(Vec3d{ 10, 1, 0 });
    Step(0.1);
    ASSERT_EQ(Partition.LastTraversal().Status, DockTraversalStatus::Crossed);
    Step(0.1);
    ASSERT_NE(Zone(kHub), nullptr);
    EXPECT_TRUE(Zone(kHub)->Participation.Logic) << "the zone just left stopped thinking at once";

    Step(1.0);
    Step(1.0);
    Step();
    ASSERT_NE(Zone(kHub), nullptr) << "the zone left behind went before it lingered";
    EXPECT_FALSE(Zone(kHub)->Participation.Any()) << "a lingering zone still takes part";
}

TEST_F(WorldPartitionRuntimeTest, NoNeighborLogicHopsLeavesTheGraceRecordWithoutLogic)
{
    LoadFixture(WorldPartitionStreamingConfig{ .HopCount = 0, .LingerSeconds = 2.0, .NeighborLogicHops = 0 });
    Partition.PinZone(kHallway, ZoneParticipation{ .Physics = true });
    Partition.SetFocus(Vec3d{ 0, 1, 0 });
    Step();
    Step();

    Partition.SetFocus(Vec3d{ 10, 1, 0 });
    Step(0.1);
    ASSERT_EQ(Partition.LastTraversal().Status, DockTraversalStatus::Crossed);
    Step(0.1);
    ASSERT_NE(Zone(kHub), nullptr);
    EXPECT_TRUE(Zone(kHub)->Participation.Physics);
    EXPECT_FALSE(Zone(kHub)->Participation.Logic);
}

TEST_F(WorldPartitionRuntimeTest, LingerExpiresThroughQueuedFinalDetach)
{
    LoadFixture(WorldPartitionStreamingConfig{
        .HopCount = 0,
        .LingerSeconds = 3.0,
    });
    Partition.SetFocus(kHub);
    Partition.PinZone(kHallway, ZoneParticipation{});
    Step();
    ASSERT_NE(Zone(kHallway), nullptr);

    Partition.UnpinZone(kHallway);
    Step(1.0);
    EXPECT_NE(Zone(kHallway), nullptr);
    Step(1.9);
    EXPECT_NE(Zone(kHallway), nullptr);
    Step(0.1);

    EXPECT_EQ(Zone(kHallway), nullptr);
    EXPECT_NE(Zone(kHub), nullptr);
}

TEST_F(WorldPartitionRuntimeTest, RedemandResetsLingerClock)
{
    LoadFixture(WorldPartitionStreamingConfig{
        .HopCount = 0,
        .LingerSeconds = 3.0,
    });
    Partition.SetFocus(kHub);
    Partition.PinZone(kHallway, ZoneParticipation{});
    Step();

    Partition.UnpinZone(kHallway);
    Step(2.0);
    ASSERT_NE(Zone(kHallway), nullptr);

    Partition.PinZone(kHallway, ZoneParticipation{});
    Step();
    Partition.UnpinZone(kHallway);
    Step(2.0);
    EXPECT_NE(Zone(kHallway), nullptr);
    Step(1.0);
    EXPECT_EQ(Zone(kHallway), nullptr);
}

TEST_F(WorldPartitionRuntimeTest, AZoneDemandedWhileItDetachesIsLoadedAgainOnceItHasGone)
{
    LoadFixture(WorldPartitionStreamingConfig{ .HopCount = 0 });
    Partition.SetFocus(kHub);
    Partition.PinZone(kHallway, ZoneParticipation{});
    Step();
    ASSERT_NE(Zone(kHallway), nullptr);

    ASSERT_TRUE(RuntimeWorldState.RequestDetach(kHallway));
    RuntimeWorldState.FlushLifecycleRequests();
    ASSERT_EQ(Zone(kHallway)->State, RuntimeZoneLoadState::Detaching);
    Partition.Update(0.0, Loader, RuntimeWorldState);
    EXPECT_FALSE(Loader.IsLoading(kHallway)) << "a load began for a zone still in the world";

    ProcessResidency();
    ASSERT_EQ(Zone(kHallway), nullptr);
    Step();
    Step();
    ASSERT_NE(Zone(kHallway), nullptr);
    EXPECT_EQ(Zone(kHallway)->State, RuntimeZoneLoadState::Resident);
}

TEST_F(WorldPartitionRuntimeTest, UndemandedQueuedLoadCancelsBeforePackageBuild)
{
    LoadFixture(WorldPartitionStreamingConfig{ .HopCount = 0 });
    Partition.SetFocus(kHub);
    Partition.PinZone(kHallway, ZoneParticipation{});

    Partition.Update(0.0, Loader, RuntimeWorldState);
    ASSERT_TRUE(Loader.IsLoading(kHallway));

    Partition.UnpinZone(kHallway);
    Partition.Update(0.0, Loader, RuntimeWorldState);

    EXPECT_FALSE(Loader.IsLoading(kHallway));
    Tasks.PumpWork();
    Tasks.DrainCompletions();
    ProcessResidency();
    EXPECT_EQ(Zone(kHallway), nullptr);
}

TEST_F(WorldPartitionRuntimeTest, ParticipationLeasesComposeByUnionAndReleaseIndependently)
{
    LoadFixture(WorldPartitionStreamingConfig{
        .HopCount = 0,
        .LingerSeconds = 30.0,
    });
    Partition.SetFocus(kHub);

    const ParticipationLeaseId logic =
        Partition.AcquireParticipationLease(
            kHallway,
            ZoneParticipation{ .Logic = true });
    const ParticipationLeaseId audio =
        Partition.AcquireParticipationLease(
            kHallway,
            ZoneParticipation{ .Audio = true });

    EXPECT_TRUE(Partition.IsParticipationLeaseValid(logic));
    EXPECT_TRUE(Partition.IsParticipationLeaseValid(audio));
    EXPECT_EQ(Partition.ParticipationLeaseCount(), 2u);

    Step();
    Step();

    ASSERT_NE(Zone(kHallway), nullptr);
    EXPECT_TRUE(Zone(kHallway)->Participation.Logic);
    EXPECT_TRUE(Zone(kHallway)->Participation.Audio);

    ASSERT_TRUE(Partition.ReleaseParticipationLease(logic));
    Step();
    EXPECT_FALSE(Zone(kHallway)->Participation.Logic);
    EXPECT_TRUE(Zone(kHallway)->Participation.Audio);
    EXPECT_FALSE(Partition.IsParticipationLeaseValid(logic));
    EXPECT_TRUE(Partition.IsParticipationLeaseValid(audio));

    ASSERT_TRUE(Partition.ReleaseParticipationLease(audio));
    Step();
    EXPECT_FALSE(Zone(kHallway)->Participation.Logic);
    EXPECT_FALSE(Zone(kHallway)->Participation.Audio);
    EXPECT_EQ(Partition.ParticipationLeaseCount(), 0u);
}

TEST_F(WorldPartitionRuntimeTest, ForcedInvalidationMakesLeaseTokensStale)
{
    LoadFixture();
    const ParticipationLeaseId first =
        Partition.AcquireParticipationLease(
            kHallway,
            ZoneParticipation{ .Physics = true });
    const ParticipationLeaseId second =
        Partition.AcquireParticipationLease(
            kHallway,
            ZoneParticipation{ .Logic = true });

    EXPECT_EQ(Partition.InvalidateParticipationLeases(kHallway), 2u);
    EXPECT_FALSE(Partition.IsParticipationLeaseValid(first));
    EXPECT_FALSE(Partition.IsParticipationLeaseValid(second));
    EXPECT_FALSE(Partition.ReleaseParticipationLease(first));
    EXPECT_FALSE(Partition.ReleaseParticipationLease(second));
    EXPECT_EQ(Partition.ParticipationLeaseCount(), 0u);
}

TEST_F(WorldPartitionRuntimeTest, ALeaseReportsWhetherItIsHonouredAndItsOwnDemandReason)
{
    LoadFixture(WorldPartitionStreamingConfig{ .HopCount = 0, .LingerSeconds = 30.0 });
    Partition.SetFocus(kHub);
    const ParticipationLeaseId lease =
        Partition.AcquireParticipationLease(kHallway, ZoneParticipation{ .Physics = true });
    EXPECT_EQ(Partition.LeaseState(lease), ParticipationLeaseState::Waiting);

    Step();
    Step();
    ASSERT_NE(Zone(kHallway), nullptr);
    Step();
    EXPECT_EQ(Partition.LeaseState(lease), ParticipationLeaseState::Honoured);
    const auto record = std::find_if(Partition.DemandRecords().begin(), Partition.DemandRecords().end(),
                                     [](const ZoneDemandRecord& demand) { return demand.Zone == kHallway; });
    ASSERT_NE(record, Partition.DemandRecords().end());
    EXPECT_TRUE(IsDemandedFor(*record, ZoneDemandReason::ParticipationLease));
    EXPECT_FALSE(IsDemandedFor(*record, ZoneDemandReason::ExplicitPin));

    EXPECT_EQ(Partition.InvalidateParticipationLeases(kHallway), 1u);
    EXPECT_EQ(Partition.LeaseState(lease), ParticipationLeaseState::Invalid);
}

TEST_F(WorldPartitionRuntimeTest, ALeaseOnAZoneThatFailedToLoadSaysSo)
{
    LoadFixture(WorldPartitionStreamingConfig{ .HopCount = 0, .LingerSeconds = 30.0 });
    Refused = kHallway;
    Partition.SetFocus(kHub);
    const ParticipationLeaseId lease =
        Partition.AcquireParticipationLease(kHallway, ZoneParticipation{ .Physics = true });
    for (int frame = 0; frame < 4; ++frame)
        Step();
    EXPECT_EQ(Zone(kHallway), nullptr);
    EXPECT_EQ(Partition.LeaseState(lease), ParticipationLeaseState::LoadFailed);
}

TEST_F(WorldPartitionRuntimeTest, RelocatingFocusThroughALinkTakesTheZoneAndRestartsTheSweep)
{
    LoadFixture();
    const Vec3d byTheHubDoor{ 8, 1, 0 };
    const Vec3d inTheArena{ 30, 1, 0 };
    Partition.SetFocus(byTheHubDoor);
    ASSERT_EQ(Partition.FocusZone(), kHub);

    // A link carries the focus to the arena; the zone is the link's, never the position's.
    ASSERT_TRUE(Partition.RelocateFocus(kPrimaryFocusSource, kArena, inTheArena));
    EXPECT_EQ(Partition.FocusZone(), kArena);

    // The next position is swept from the arrival, not through the hub's dock behind it.
    Partition.SetFocus(inTheArena + Vec3d{ 0.5f, 0, 0 });
    Step();
    EXPECT_EQ(Partition.LastTraversal().Status, DockTraversalStatus::None);
    EXPECT_EQ(Partition.FocusZone(), kArena);

    const std::size_t sources = Partition.FocusSourceCount();
    EXPECT_FALSE(Partition.RelocateFocus(FocusSourceId{ 77 }, kArena, inTheArena))
        << "a source nobody holds is left alone";
    EXPECT_FALSE(Partition.RelocateFocus(kPrimaryFocusSource, ZoneId{ 0xff }, inTheArena));
    EXPECT_EQ(Partition.FocusSourceCount(), sources);
}

TEST_F(WorldPartitionRuntimeTest, AJumpFollowedByPositionAloneSweepsThroughTheDocksBetween)
{
    LoadFixture();
    Partition.SetFocus(Vec3d{ 8, 1, 0 });
    Partition.SetFocus(Vec3d{ 30, 1, 0 });
    Step();
    EXPECT_NE(Partition.FocusZone(), kArena) << "why a link crossing relocates focus by zone";
}

TEST_F(WorldPartitionRuntimeTest, ManifestReloadInvalidatesOutstandingLeases)
{
    LoadFixture();
    const ParticipationLeaseId lease =
        Partition.AcquireParticipationLease(
            kArena,
            ZoneParticipation{ .Logic = true });
    ASSERT_TRUE(Partition.IsParticipationLeaseValid(lease));

    std::string error;
    ASSERT_TRUE(Partition.LoadManifest(FixtureManifest(), &error))
        << error;

    EXPECT_FALSE(Partition.IsParticipationLeaseValid(lease));
    EXPECT_EQ(Partition.ParticipationLeaseCount(), 0u);
}

TEST_F(WorldPartitionRuntimeTest, DemandRecordsRemainDeterministicallySorted)
{
    LoadFixture();
    Partition.SetFocus(kHallway);
    Step();
    Step();

    std::vector<ZoneId> first;
    for (const ZoneDemandRecord& record : Partition.DemandRecords())
        first.push_back(record.Zone);

    Partition.Update(0.0, Loader, RuntimeWorldState);
    RuntimeWorldState.FlushLifecycleRequests();

    std::vector<ZoneId> second;
    for (const ZoneDemandRecord& record : Partition.DemandRecords())
        second.push_back(record.Zone);

    EXPECT_EQ(first, second);
    ASSERT_GE(first.size(), 3u);
    for (std::size_t index = 1; index < first.size(); ++index)
        EXPECT_LT(first[index - 1].Value, first[index].Value);
}

TEST_F(WorldPartitionRuntimeTest, EveryDemandRecordCarriesAtLeastOneReason)
{
    // Reasons is the only record of why a zone is demanded, so a record that
    // carries none is indistinguishable from one that should not exist. The
    // linger and traversal-grace paths layer records on after the demand pass,
    // which is where an unexplained record would come from.
    LoadFixture(WorldPartitionStreamingConfig{ .HopCount = 1, .LingerSeconds = 2.0 });
    Partition.SetFocus(Vec3d{ 0, 1, 0 });
    Step();
    Step();
    Partition.SetFocus(Vec3d{ 10, 1, 0 });
    Step(0.1);

    ASSERT_FALSE(Partition.DemandRecords().empty());
    for (const ZoneDemandRecord& record : Partition.DemandRecords())
        EXPECT_FALSE(record.Reasons.empty())
            << "zone " << ZoneIdToString(record.Zone) << " is demanded for no reason";
}

TEST_F(WorldPartitionRuntimeTest, OverlappingZoneAabbsAreLegal)
{
    // Hallway's bounds stretched to overlap Hub over x in [7, 8].
    WorldPartitionManifest manifest = FixtureManifest();
    manifest.Zones[1].Bounds = Aabb3d::FromMinMax(
        Vec3d{ 7, 0, -2 },
        Vec3d{ 20, 4, 2 });
    std::string error;
    EXPECT_TRUE(Partition.LoadManifest(std::move(manifest), &error)) << error;
}

TEST_F(WorldPartitionRuntimeTest, ExplicitRelocationInNoZoneFocusesNearestZone)
{
    LoadFixture();
    Partition.SetFocus(kHub);
    // Far east of every bounds: the nearest zone (Arena, x up to 40) wins;
    // the stale previous focus does not survive.
    Partition.RelocateFocus(Vec3d{ 1000.0, 0.0, 0.0 });
    EXPECT_EQ(Partition.FocusZone(), kArena);
    // Hovering above the Hub's box focuses the Hub: the floor-slab case
    // (derived bounds hug geometry; the pawn transform rides above them).
    Partition.RelocateFocus(Vec3d{ 0.0, 10.0, 0.0 });
    EXPECT_EQ(Partition.FocusZone(), kHub);
}

TEST_F(WorldPartitionRuntimeTest, CoincidentZoneAabbsUseDeterministicAndPreferredResolution)
{
    WorldPartitionManifest tie = FixtureManifest();
    tie.Zones[1].Bounds = tie.Zones[0].Bounds;
    std::string error;
    ASSERT_TRUE(Partition.LoadManifest(std::move(tie), &error)) << error;
    const ZoneContainmentResult deterministic = Partition.ResolveZoneAt(Vec3d{}, {});
    EXPECT_TRUE(deterministic.Ambiguous);
    EXPECT_EQ(deterministic.Chosen, kHub);
    EXPECT_EQ(Partition.ResolveZoneAt(Vec3d{}, kHallway).Chosen, kHallway);
}

TEST(WorldPartitionRuntimeThreaded, MidBuildCancellationRetriesThenDetaches)
{
    LoggingProvider logging;
    AsyncTaskQueue tasks(1);
    const WorldComponentSchema schema = EmptySchema();
    RuntimeWorld runtimeWorld(schema);
    ComponentSerializerRegistry serializers;
    SceneSerializationContext sceneContext(logging);
    RuntimeFrameLoop frameLoop;
    AsyncZoneLoader loader(
        tasks,
        runtimeWorld,
        schema,
        serializers,
        sceneContext,
        frameLoop);

    std::atomic<bool> started{ false };
    std::atomic<bool> release{ false };
    WorldPartitionRuntime partition(
        [&](const ZoneHeader& header)
        {
            ZoneLoadRecipe recipe;
            if (header.Id == kHallway)
            {
                recipe.Build = [&](EntityBuildPackage& package)
                {
                    started = true;
                    while (!release)
                    {
                        std::this_thread::sleep_for(
                            std::chrono::milliseconds(1));
                    }
                    package.CreateEntity();
                };
            }
            else
            {
                recipe.Build = [](EntityBuildPackage& package)
                {
                    package.CreateEntity();
                };
            }
            return recipe;
        },
        WorldPartitionStreamingConfig{
            .HopCount = 0,
            .LingerSeconds = 0.0,
        });

    std::string error;
    ASSERT_TRUE(partition.LoadManifest(FixtureManifest(), &error))
        << error;
    partition.SetFocus(kHub);
    partition.PinZone(kHallway, ZoneParticipation{});
    partition.Update(0.0, loader, runtimeWorld);

    const auto deadline =
        std::chrono::steady_clock::now()
        + std::chrono::seconds(10);
    while (!started)
    {
        ASSERT_LT(std::chrono::steady_clock::now(), deadline);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    partition.UnpinZone(kHallway);
    partition.Update(0.0, loader, runtimeWorld);
    EXPECT_TRUE(loader.IsLoading(kHallway));

    bool reportedLingering = false;
    for (const ZoneDemandRecord& record : partition.DemandRecords())
    {
        if (record.Zone == kHallway)
            reportedLingering = IsDemandedFor(record, ZoneDemandReason::Linger);
    }
    EXPECT_TRUE(reportedLingering);

    release = true;
    while (loader.IsLoading(kHallway))
    {
        tasks.DrainCompletions();
        ASSERT_LT(std::chrono::steady_clock::now(), deadline);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    while (runtimeWorld.FindZone(kHallway) != nullptr)
    {
        partition.Update(0.1, loader, runtimeWorld);
        runtimeWorld.FlushLifecycleRequests();
        tasks.DrainCompletions();
        runtimeWorld.FlushLifecycleRequests();
        (void)runtimeWorld.BeginResidencyProcessing();
        runtimeWorld.FinalizeResidencyProcessing();
        ASSERT_LT(std::chrono::steady_clock::now(), deadline);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    EXPECT_EQ(runtimeWorld.FindZone(kHallway), nullptr);
}

// Lease slots are recycled, so the generation is what stops an old token from
// acting on the lease that took its index. WorldPartitionRuntime.h states the
// guarantee outright: a stale token never releases a reused slot.
TEST_F(WorldPartitionRuntimeTest, AStaleTokenCannotReleaseAReusedSlot)
{
    LoadFixture();

    const ParticipationLeaseId first = Partition.AcquireParticipationLease(
        kHallway, ZoneParticipation{ .Physics = true });
    ASSERT_TRUE(Partition.ReleaseParticipationLease(first));

    const ParticipationLeaseId second = Partition.AcquireParticipationLease(
        kHallway, ZoneParticipation{ .Logic = true });
    ASSERT_EQ(first.Index, second.Index) << "the slot was not recycled, so this "
                                            "does not test aliasing";
    EXPECT_NE(first.Generation, second.Generation);

    EXPECT_FALSE(Partition.IsParticipationLeaseValid(first));
    EXPECT_TRUE(Partition.IsParticipationLeaseValid(second));
    EXPECT_FALSE(Partition.ReleaseParticipationLease(first))
        << "a stale token released the lease that reused its slot";
    EXPECT_TRUE(Partition.IsParticipationLeaseValid(second));
    EXPECT_EQ(Partition.ParticipationLeaseCount(), 1u);
}

//=============================================================================
// Several players at once
//
// An authority streams around every connected player, so what it holds resident
// is the union of their neighborhoods. Hub <-> Hallway <-> Arena is the smallest
// world that can tell the difference: with hop zero, one player in the Hub and
// one in the Arena demand two zones that no single focus would ever ask for
// together.
//=============================================================================

namespace
{
    constexpr FocusSourceId kFirstPlayer{ 1 };
    constexpr FocusSourceId kSecondPlayer{ 2 };
}

TEST_F(WorldPartitionRuntimeTest, ResidencyIsTheUnionOfEveryPlayersNeighborhood)
{
    WorldPartitionStreamingConfig config;
    config.HopCount = 0;  // focus only, so the union is unmistakable
    LoadFixture(config);

    Partition.SetFocus(kFirstPlayer, kHub);
    Partition.SetFocus(kSecondPlayer, kArena);
    Step();
    Step();

    EXPECT_NE(Zone(kHub), nullptr) << "the first player's zone is not resident";
    EXPECT_NE(Zone(kArena), nullptr) << "the second player's zone is not resident";
    EXPECT_EQ(Partition.FocusSourceCount(), 2u);
}

// Each focus keeps full participation, because a zone the authority does not
// simulate is a player nothing happens around.
TEST_F(WorldPartitionRuntimeTest, EveryPlayersOwnZoneIsSimulated)
{
    WorldPartitionStreamingConfig config;
    config.HopCount = 0;
    LoadFixture(config);

    Partition.SetFocus(kFirstPlayer, kHub);
    Partition.SetFocus(kSecondPlayer, kArena);
    Step();
    Step();

    for (const ZoneId zone : { kHub, kArena })
    {
        const RuntimeZoneRecord* record = Zone(zone);
        ASSERT_NE(record, nullptr);
        EXPECT_TRUE(record->Participation.Logic)
            << "zone " << zone.Value << " has a player in it and is not simulated";
    }
}

// The hook LoadedLevel installs, against this fixture's partition, with the player as the followed entity.
TEST_F(WorldPartitionRuntimeTest, PuttingTheFollowedEntityInAnotherZoneWithoutCrossingADockMovesItsFocusThere)
{
    LoadFixture({});
    World entities;
    entities.RegisterComponent<LocalTransform>();
    entities.RegisterComponent<WorldTransform>();
    entities.RegisterComponent<Parent>();
    const EntityId player = entities.CreateEntity();
    entities.AddComponent<LocalTransform>(player, LocalTransform{});
    Partition.SetFocus(Vec3d{ 0, 1, 0 });
    entities.SetResource(ZonePlacement{
        .PartitionAt = {},
        .PartitionOfFocusFollowing = {},
        .RelocateFocusFollowing =
            [this, player](EntityId subject, const Vec3d& position) {
                if (subject == player)
                    Partition.RelocateFocus(kPrimaryFocusSource, position);
            },
        .SourceFollowing = {},
        .FocusSubjects = {},
        .Topology = {},
    });
    ASSERT_EQ(Partition.FocusZone(), kHub);

    ASSERT_EQ(PlaceEntity(entities, player, Vec3d{ 30, 1, 0 }), PlacementOutcome::Placed);

    EXPECT_EQ(Partition.FocusZone(), kArena);
}

TEST_F(WorldPartitionRuntimeTest, RelocatingAFocusWhereItsBoundsStillHoldItKeepsItsZone)
{
    WorldPartitionManifest manifest = FixtureManifest();
    manifest.Zones[1].Bounds = Aabb3d::FromMinMax(Vec3d{ 7, 0, -2 }, Vec3d{ 20, 4, 2 });
    std::string error;
    ASSERT_TRUE(Partition.LoadManifest(std::move(manifest), &error)) << error;
    Partition.SetFocus(kHub);
    Partition.RelocateFocus(Vec3d{ 7.5, 1, 0 });
    EXPECT_EQ(Partition.FocusZone(), kHub) << "in both zones' bounds, the focus stays where it was, not in the smaller";
}

// A player leaving releases what they alone were holding -- through linger,
// like anything else that stops being demanded, rather than by tearing it out.
TEST_F(WorldPartitionRuntimeTest, SourceRemovalReleasesItsDemand)
{
    WorldPartitionStreamingConfig config;
    config.HopCount = 0;
    config.LingerSeconds = 1.0;
    LoadFixture(config);

    Partition.SetFocus(kFirstPlayer, kHub);
    Partition.SetFocus(kSecondPlayer, kArena);
    Step();
    Step();
    ASSERT_NE(Zone(kArena), nullptr);

    EXPECT_TRUE(Partition.RemoveFocusSource(kSecondPlayer));
    EXPECT_FALSE(Partition.RemoveFocusSource(kSecondPlayer)) << "removed twice";

    // Still there while it lingers: a player disconnecting mid-frame must not
    // pull the floor out from under whatever is still finishing there.
    Step(0.25);
    EXPECT_NE(Zone(kArena), nullptr) << "the zone went without lingering at all";

    Step(2.0);
    Step();
    EXPECT_EQ(Zone(kArena), nullptr) << "nothing released the departed player's zone";
    EXPECT_NE(Zone(kHub), nullptr) << "the remaining player lost their own zone";
}

// The case that motivates focus immunity surviving the merge: one player's zone
// must not expire because a different player stopped asking for it.
TEST_F(WorldPartitionRuntimeTest, OnePlayerLeavingDoesNotUnloadAnotherStandingStill)
{
    WorldPartitionStreamingConfig config;
    config.HopCount = 1;
    config.LingerSeconds = 0.0;
    LoadFixture(config);

    // Both in the Hallway, so every zone they demand is demanded by both.
    Partition.SetFocus(kFirstPlayer, kHallway);
    Partition.SetFocus(kSecondPlayer, kHallway);
    Step();
    Step();
    ASSERT_NE(Zone(kHallway), nullptr);

    EXPECT_TRUE(Partition.RemoveFocusSource(kSecondPlayer));
    Step(1.0);
    Step();

    const RuntimeZoneRecord* record = Zone(kHallway);
    ASSERT_NE(record, nullptr) << "the remaining player was unloaded out from "
                                 "under themselves";
    EXPECT_TRUE(record->Participation.Logic);
}

// Two players walking through different doors on the same frame is the ordinary
// case rather than a conflict, and each has to be swept through its own door.
TEST_F(WorldPartitionRuntimeTest, EachPlayerCrossesItsOwnDoorway)
{
    WorldPartitionStreamingConfig config;
    config.HopCount = 1;
    LoadFixture(config);

    Partition.SetFocus(kFirstPlayer, Vec3d{ 0, 2, 0 });    // Hub
    Partition.SetFocus(kSecondPlayer, Vec3d{ 30, 2, 0 });  // Arena
    Step();
    Step();
    ASSERT_EQ(Partition.FocusZone(kFirstPlayer), kHub);
    ASSERT_EQ(Partition.FocusZone(kSecondPlayer), kArena);

    // Both step toward the Hallway from opposite ends, in the same frame.
    Partition.SetFocus(kFirstPlayer, Vec3d{ 12, 2, 0 });
    Partition.SetFocus(kSecondPlayer, Vec3d{ 15, 2, 0 });
    Step();
    Step();

    EXPECT_EQ(Partition.FocusZone(kFirstPlayer), kHallway);
    EXPECT_EQ(Partition.FocusZone(kSecondPlayer), kHallway);
}
