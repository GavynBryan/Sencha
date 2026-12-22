// A decision agent chooses from its table on its own clock, requests the
// option's ability, and lets a game's input change its mind, with no game.

#include "CapturedLog.h"

#include <core/assets/LooseFile.h>
#include <abilities/AbilityRegistry.h>
#include <abilities/AbilityRequestQueue.h>
#include <app/GameContexts.h>
#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetRegistry.h>
#include <core/config/EngineConfig.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/StoragePartitionSet.h>
#include <core/serialization/JsonArchive.h>
#include <ecs/World.h>
#include <ecs/WorldComponentSchema.h>
#include <gameplay_tags/GameplayTagRegistry.h>
#include <gameplay_tags/GameplayTagContainer.h>
#include <logic/Claims.h>
#include <logic/decision/DecisionAgentSystem.h>
#include <logic/selection/SelectionTableData.h>
#include <navigation/NavAgent.h>
#include <perception/ObservationMemory.h>
#include <perception/ObservationSharing.h>
#include <runtime/RuntimeFrameLoop.h>
#include <spatial/sight/SightComponents.h>
#include <spatial/candidates/CandidateEvaluator.h>
#include <world/RuntimeWorld.h>
#include <world/serialization/ComponentSerializer.h>
#include <world/serialization/ComponentSerializerRegistry.h>
#include <world/FocusPartitions.h>
#include <world/transform/TransformComponents.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace
{
    constexpr std::string_view kTablePath = "asset://data/test/choose.sdata";
    constexpr std::string_view kAct = "asset://abilities/test/act.sdata";
    constexpr std::string_view kIdle = "asset://abilities/test/idle.sdata";
    constexpr std::string_view kPlacePath = "asset://data/test/here.sdata";

    WorldComponentSchema SealedSchema()
    {
        WorldComponentSchema schema;
        schema.Seal();
        return schema;
    }

    struct AgentWorld
    {
        LoggingProvider Logging;
        ComponentSerializerRegistry Serializers;
        RuntimeAssets Assets{ Logging, Serializers, RuntimeAssets::ReferenceOnly{} };
        std::filesystem::path TableFile;
        EngineConfig Config;
        RuntimeFrameLoop Loop;
        World Entities;
        StoragePartitionSet Partitions;
        DecisionProfile Profile;
        std::optional<DecisionAgents> Agents;
        float Eager = 1.0f;
        std::uint64_t Tick = 0;
        std::uint32_t PlaceRuns = 4;
        std::vector<EntityId> LeftAlone;
        AbilityId Act;
        AbilityId Idle;
        std::filesystem::path PlaceFile;
        WorldComponentSchema PlaceSchema = SealedSchema();
        std::optional<RuntimeWorld> PlaceRuntime;
        std::optional<CandidateEvaluator> Places;

        AgentWorld()
        {
            RegisterSelectionTableData(Assets.DataTypes, Assets.DataSchemas);
            TableFile = std::filesystem::temp_directory_path()
                      / ("sencha_decision_" + std::string(testing::UnitTest::GetInstance()->current_test_info()->name())
                         + ".sdata");
            std::ofstream(TableFile, std::ios::trunc) << R"({"type":"selection.table","version":1,"data":{
                "name": "choose", "inputs": ["eager"],
                "options": [
                    { "name": "act", "considerations": [ { "input": "eager", "require": { "min": 1 } } ] },
                    { "name": "idle" } ] }})";
            EXPECT_TRUE(Assets.Registry.Register(AssetRecord{ .Type = AssetType::Data,
                                                              .SourceKind = AssetSourceKind::File,
                                                              .Path = std::string(kTablePath),
                                                              .Content = LooseFile(TableFile.generic_string()) }));

            Entities.RegisterComponent<DecisionAgent>();
            Entities.RegisterComponent<ObservationMemory>();
            Entities.RegisterComponent<WorldTransform>();
            Entities.RegisterComponent<GameplayTagContainer>();
            Entities.RegisterComponent<ObservationSharing>();
            Entities.RegisterComponent<NavAgent>();
            Partitions.Add(StoragePartitionId::Default());
            AbilityRegistry& abilities = Entities.AddResource<AbilityRegistry>();
            Act = abilities.Define(kAct, AbilityDefinition{});
            Idle = abilities.Define(kIdle, AbilityDefinition{});
            Entities.AddResource<AbilityRequestQueue>();
            (void)Entities.AddResource<GameplayTagRegistry>().RegisterTag("test.hostile");

            Profile.Table = std::string(kTablePath);
            Profile.Options = { DecisionOptionPlan{ .Option = "act", .Ability = std::string(kAct) },
                                DecisionOptionPlan{ .Option = "idle", .Ability = std::string(kIdle) } };
            Agents.emplace(DecisionAgents::Services{ .Assets = &Assets },
                           DecisionHooks{ .ProfileOf = [this](const World&, EntityId) { return &Profile; } });
            Agents->RegisterInput("eager", [this](const DecisionMoment&) { return Eager; });
        }

        ~AgentWorld()
        {
            std::error_code ec;
            std::filesystem::remove(TableFile, ec);
            if (!PlaceFile.empty())
                std::filesystem::remove(PlaceFile, ec);
        }

        // "act" goes to where the agent stands, a place spent on arrival, so it wants a place run every decision.
        void ActWherePlaced()
        {
            PlaceFile = std::filesystem::path(TableFile).replace_extension(".here.sdata");
            std::ofstream(PlaceFile, std::ios::trunc) << R"({"type":"candidates.evaluation","version":1,"data":{
                "slots": [{ "name": "self" }],
                "generators": [{ "generator": "candidates.generator.points", "arguments": { "slot": "self" } }],
                "selection": { "mode": "best" } }})";
            EXPECT_TRUE(Assets.Registry.Register(AssetRecord{ .Type = AssetType::Data,
                                                              .SourceKind = AssetSourceKind::File,
                                                              .Path = std::string(kPlacePath),
                                                              .Content = LooseFile(PlaceFile.generic_string()) }));
            Profile.Options[0].Position = std::string(kPlacePath);
            Profile.Options[0].ReplaceOnArrival = true;
            PlaceRuntime.emplace(PlaceSchema);
            Places.emplace(*PlaceRuntime, Assets.CandidateOperations);
            Agents.emplace(DecisionAgents::Services{ .Assets = &Assets, .Candidates = [this] { return &*Places; } },
                           DecisionHooks{ .ProfileOf = [this](const World&, EntityId) { return &Profile; },
                                          .Turn = [this](World&, EntityId agent, float) {
                                              return std::ranges::find(LeftAlone, agent) != LeftAlone.end() ? DecisionTurn::Skip
                                                                                             : DecisionTurn::Decide;
                                          } });
            Agents->RegisterInput("eager", [this](const DecisionMoment&) { return Eager; });
        }

        EntityId Agent()
        {
            const EntityId entity = Entities.CreateEntity();
            Entities.AddComponent<DecisionAgent>(entity, DecisionAgent{});
            Entities.AddComponent<ObservationMemory>(entity, ObservationMemory{});
            Entities.AddComponent<WorldTransform>(entity, WorldTransform{ Transform3f::Identity() });
            return entity;
        }

        void Step(int ticks = 1)
        {
            for (int i = 0; i < ticks; ++i)
            {
                Entities.GetResource<AbilityRequestQueue>().Pending.clear();
                FixedLogicContext ctx{ .Config = Config, .Runtime = Loop, .Time = FixedSimTime{ .TickIndex = ++Tick },
                                       .Entities = Entities, .Partitions = Partitions };
                Agents->Run(ctx, DecisionRunSettings{ .PlaceRuns = PlaceRuns });
            }
        }

        [[nodiscard]] bool Requested(AbilityId ability) const
        {
            for (const AbilityRequest& request : Entities.TryGetResource<AbilityRequestQueue>()->Pending)
                if (request.Kind == AbilityRequestKind::Activate && request.Ability == ability)
                    return true;
            return false;
        }
    };
}

TEST(DecisionAgents, ChoosesFromItsTableAndRequestsTheOptionsAbility)
{
    AgentWorld world;
    const EntityId agent = world.Agent();
    bool requested = false;
    for (int tick = 0; tick < 60 && !requested; ++tick)
    {
        world.Step();
        requested = world.Requested(world.Act);
    }
    EXPECT_TRUE(requested) << world.Agents->Describe(agent);
    const DecisionAgent& state = *world.Entities.TryGet<DecisionAgent>(agent);
    EXPECT_EQ(state.Option, 0u);
    EXPECT_EQ(state.Running, world.Act);
    EXPECT_GT(state.Decisions, 0u);
}

TEST(DecisionAgents, AnInputTheGameSuppliesChangesItsMind)
{
    AgentWorld world;
    const EntityId agent = world.Agent();
    world.Step(60);
    ASSERT_EQ(world.Entities.TryGet<DecisionAgent>(agent)->Option, 0u) << world.Agents->Describe(agent);
    world.Eager = 0.0f;
    world.Step(60);
    EXPECT_EQ(world.Entities.TryGet<DecisionAgent>(agent)->Option, 1u) << world.Agents->Describe(agent);
    EXPECT_NE(world.Agents->Describe(agent).find("disqualified by consideration 0"), std::string::npos);
}

TEST(DecisionAgents, AProfileLoadedAgainAtTheSameAddressIsDecidedByAfresh)
{
    AgentWorld world;
    const EntityId agent = world.Agent();
    world.Step(60);
    ASSERT_EQ(world.Entities.TryGet<DecisionAgent>(agent)->Running, world.Act) << world.Agents->Describe(agent);

    world.Profile.Options = { DecisionOptionPlan{ .Option = "act", .Ability = std::string(kIdle) },
                              DecisionOptionPlan{ .Option = "idle", .Ability = std::string(kAct) } };
    const EntityId another = world.Agent();
    world.Step(60);
    EXPECT_EQ(world.Entities.TryGet<DecisionAgent>(another)->Running, world.Idle) << world.Agents->Describe(another);
}

TEST(DecisionAgents, DecidesOnlyAsOftenAsItsProfileSays)
{
    AgentWorld world;
    world.Profile.DecisionSeconds = 1.0f;
    const EntityId agent = world.Agent();
    world.Step(60);
    const std::uint32_t inASecond = world.Entities.TryGet<DecisionAgent>(agent)->Decisions;
    EXPECT_GE(inASecond, 1u);
    EXPECT_LE(inASecond, 2u);
}

namespace
{
    EntityId Loaded(AgentWorld& world, const DecisionAgent& saved)
    {
        const EntityId writer = world.Entities.CreateEntity();
        world.Entities.AddComponent<DecisionAgent>(writer, saved);
        ComponentSerializer<DecisionAgent> agents;
        SceneSerializationContext context(world.Logging);
        context.Purpose = SceneRecordPurpose::Save;
        JsonWriteArchive writing;
        EXPECT_TRUE(agents.Save(writing, writer, world.Entities, context));
        const JsonValue record = writing.TakeValue();
        world.Entities.DestroyEntity(writer);
        world.Step(13);

        const EntityId agent = world.Agent();
        JsonReadArchive reading(record);
        EXPECT_TRUE(agents.LoadIntoWorld(reading, agent, world.Entities, context));
        return agent;
    }

    void FollowLastSeen(AgentWorld& world)
    {
        world.Profile.Hostile = "test.hostile";
        world.Profile.Options[0].ToLastSeen = true;
    }
}

TEST(DecisionAgents, AnAgentEngagedWhenSavedHeadsForItsLastContactAfterALoadAndTakesItsTargetAgain)
{
    AgentWorld world;
    FollowLastSeen(world);
    DecisionAgent saved;
    saved.Engaged = true;
    saved.ContactPosition = Vec3d(6.0f, 0.0f, -3.0f);
    saved.SecondsSinceContact = 2.0f;
    const EntityId agent = Loaded(world, saved);

    world.Step(60);
    const DecisionAgent& state = *world.Entities.TryGet<DecisionAgent>(agent);
    ASSERT_TRUE(state.HasDestination) << world.Agents->Describe(agent);
    EXPECT_FLOAT_EQ(state.Destination.X, 6.0f);
    EXPECT_FLOAT_EQ(state.Destination.Z, -3.0f);
    EXPECT_FALSE(state.Target.IsValid());

    const EntityId target = world.Entities.CreateEntity();
    GameplayTagContainer hostile;
    (void)hostile.Grant(world.Entities.GetResource<GameplayTagRegistry>().FindTag("test.hostile"));
    world.Entities.AddComponent<GameplayTagContainer>(target, hostile);
    ObservationMemory& memory = *world.Entities.TryGet<ObservationMemory>(agent);
    memory.Entries[0] = ObservationMemoryEntry{};
    memory.Entries[0].Subject = target;
    memory.Entries[0].Position = Vec3d(8.0f, 0.0f, -3.0f);
    memory.Entries[0].Confidence = 1.0f;
    memory.Count = 1;
    world.Step(60);
    EXPECT_EQ(world.Entities.TryGet<DecisionAgent>(agent)->Target, target) << world.Agents->Describe(agent);
}

TEST(DecisionAgents, AnAgentIdleWhenSavedIsIdleAfterALoad)
{
    AgentWorld world;
    FollowLastSeen(world);
    const EntityId agent = Loaded(world, DecisionAgent{});
    world.Step(60);
    const DecisionAgent& state = *world.Entities.TryGet<DecisionAgent>(agent);
    EXPECT_FALSE(state.Engaged);
    EXPECT_FALSE(state.HasDestination) << world.Agents->Describe(agent);
}

namespace
{
    constexpr std::string_view kSquad = "test.squad";

    // "act" holds a place in a claim sized to `share` of the squad.
    void ClaimAct(AgentWorld& world, float share)
    {
        GameplayTagRegistry& tags = world.Entities.GetResource<GameplayTagRegistry>();
        (void)tags.RegisterTag(kSquad);
        (void)tags.RegisterTag("test.claim.act");
        world.Entities.AddResource<ClaimBoard>();
        world.Profile.Options[0].Claim = "test.claim.act";
        world.Profile.Options[0].ClaimCount = 0;
        world.Profile.Options[0].ClaimShare = share;
    }

    void JoinSquad(AgentWorld& world, EntityId entity)
    {
        GameplayTagContainer held{};
        (void)held.Grant(world.Entities.GetResource<GameplayTagRegistry>().FindTag(kSquad));
        world.Entities.AddComponent<GameplayTagContainer>(entity, held);
    }

    std::vector<EntityId> SquadAgents(AgentWorld& world, int count)
    {
        std::vector<EntityId> agents;
        for (int i = 0; i < count; ++i)
        {
            const EntityId agent = agents.emplace_back(world.Agent());
            JoinSquad(world, agent);
            world.Entities.AddComponent<ObservationSharing>(agent, ObservationSharing{ .Group = kSquad });
        }
        return agents;
    }

    int Acting(AgentWorld& world, std::span<const EntityId> agents)
    {
        return static_cast<int>(std::ranges::count_if(agents, [&](EntityId agent) {
            return std::as_const(world.Entities).TryGet<DecisionAgent>(agent)->Option == 0u;
        }));
    }
}

TEST(DecisionAgents, APassCountsItsGroupOnceHoweverManyOfItsAgentsDecide)
{
    AgentWorld world;
    world.Profile.DecisionSeconds = 0.0f;
    ClaimAct(world, 0.5f);
    const std::vector<EntityId> agents = SquadAgents(world, 16);
    world.Step(30);
    const DecisionRunStats stats = world.Agents->Stats();
    EXPECT_GT(stats.Decisions, 4 * stats.Ticks);
    EXPECT_LE(stats.GroupCounts, stats.Ticks);
    EXPECT_EQ(Acting(world, agents), 8);

    const GameplayTagId squad = world.Entities.GetResource<GameplayTagRegistry>().FindTag(kSquad);
    const std::uint64_t walked = world.Agents->Stats().GroupCounts;
    EXPECT_TRUE(std::ranges::equal(world.Agents->GroupMembers(world.Entities, squad), agents));
    EXPECT_EQ(world.Agents->Stats().GroupCounts, walked) << "the last pass's list is lent, not walked again";
}

TEST(DecisionAgents, AGroupCountsOnlyItsMembersWhereThePassThinks)
{
    AgentWorld world;
    ClaimAct(world, 0.5f);
    const std::vector<EntityId> agents = SquadAgents(world, 4);
    constexpr StoragePartitionId kAsleep{ 6 };
    for (int i = 0; i < 4; ++i)
    {
        const EntityId frozen = world.Entities.CreateEntity(kAsleep);
        JoinSquad(world, frozen);
    }
    world.Step(30);
    const GameplayTagId squad = world.Entities.GetResource<GameplayTagRegistry>().FindTag(kSquad);
    EXPECT_TRUE(std::ranges::equal(world.Agents->GroupMembers(world.Entities, squad), agents))
        << "members frozen in a zone that does not think were counted";
    EXPECT_EQ(Acting(world, agents), 2) << "the claim's share grew with members that cannot move";
}

TEST(DecisionAgents, AClaimSharedByTheGroupGrowsWithItFromOnePassToTheNext)
{
    AgentWorld world;
    ClaimAct(world, 0.5f);
    const std::vector<EntityId> agents = SquadAgents(world, 2);
    world.Step(30);
    ASSERT_EQ(Acting(world, agents), 1) << world.Agents->Describe(agents[1]);
    for (int i = 0; i < 2; ++i)
        JoinSquad(world, world.Entities.CreateEntity());
    world.Step(30);
    EXPECT_EQ(Acting(world, agents), 2) << world.Agents->Describe(agents[1]);
}

namespace
{
    std::vector<EntityId> Agents(AgentWorld& world, int count)
    {
        std::vector<EntityId> agents;
        for (int i = 0; i < count; ++i)
            agents.push_back(world.Agent());
        return agents;
    }

    const DecisionAgent& StateOf(AgentWorld& world, EntityId agent)
    {
        return *std::as_const(world.Entities).TryGet<DecisionAgent>(agent);
    }
}

TEST(DecisionAgents, PlaceRunsGoToWhoeverHasWaitedLongestSoNoAgentStarves)
{
    AgentWorld world;
    world.ActWherePlaced();
    world.Profile.DecisionSeconds = 0.0f;
    world.PlaceRuns = 1;
    const std::vector<EntityId> agents = Agents(world, 8);
    world.Step(30);
    float longest = 0.0f;
    for (int tick = 0; tick < 60; ++tick)
    {
        world.Step();
        longest = std::max(longest, StateOf(world, agents.back()).DestinationSeconds);
    }
    for (const EntityId agent : agents)
        EXPECT_TRUE(StateOf(world, agent).HasDestination) << world.Agents->Describe(agent);
    EXPECT_LE(longest, 9.5f / 60.0f) << "eight in line and one run a tick: a turn comes round within nine ticks";
}

TEST(DecisionAgents, AnAgentWaitingForAPlaceRunDecidesOnlyOnItsOwnClockAndKeepsItsTurn)
{
    AgentWorld world;
    world.ActWherePlaced();
    world.Profile.DecisionSeconds = 0.25f;
    world.PlaceRuns = 0;
    const std::vector<EntityId> agents = Agents(world, 4);
    world.Step(30);
    ASSERT_EQ(world.Agents->Stats().Waiting, 4u);
    const std::uint64_t decided = world.Agents->Stats().Decisions;
    world.Step(30);
    EXPECT_LE(world.Agents->Stats().Decisions - decided, 4u * 3u) << "a waiter re-decided more often than its clock";
    EXPECT_EQ(world.Agents->Stats().Waiting, 4u) << "a waiter that chose the same option again lost its turn";
}

namespace
{
    constexpr std::string_view kStrike = "asset://abilities/test/strike.sdata";

    // "strike" needs no place and beats "act" when the target is near.
    AbilityId StrikeWhenNear(AgentWorld& world, float& near)
    {
        std::ofstream(world.TableFile, std::ios::trunc) << R"({"type":"selection.table","version":1,"data":{
            "name": "choose", "inputs": ["eager", "near"],
            "options": [
                { "name": "strike", "considerations": [ { "input": "near", "require": { "min": 1 } } ] },
                { "name": "act", "considerations": [ { "input": "eager", "require": { "min": 1 } } ] },
                { "name": "idle" } ] }})";
        const AbilityId strike = world.Entities.GetResource<AbilityRegistry>().Define(kStrike, AbilityDefinition{});
        world.Profile.Options.insert(world.Profile.Options.begin(),
                                     DecisionOptionPlan{ .Option = "strike", .Ability = std::string(kStrike) });
        world.Agents->RegisterInput("near", [&near](const DecisionMoment&) { return near; });
        return strike;
    }

    // Ticks from the target coming near until every agent has chosen to strike; -1 for one that never did.
    int TicksToStrike(AgentWorld& world, const std::vector<EntityId>& agents, float& near)
    {
        near = 1.0f;
        for (int tick = 1; tick <= 240; ++tick)
        {
            world.Step();
            if (std::ranges::all_of(agents, [&](EntityId agent) { return StateOf(world, agent).Option == 0u; }))
                return tick;
        }
        return -1;
    }
}

TEST(DecisionAgents, AWaiterTakesAnOptionThatNeedsNoPlaceOnItsOwnClockAndLeavesTheLine)
{
    AgentWorld world;
    world.ActWherePlaced();
    float near = 0.0f;
    (void)StrikeWhenNear(world, near);
    world.Profile.DecisionSeconds = 0.2f;
    world.PlaceRuns = 0;
    const std::vector<EntityId> agents = Agents(world, 4);
    world.Step(30);
    ASSERT_EQ(world.Agents->Stats().Waiting, 4u);

    const int ticks = TicksToStrike(world, agents, near);
    EXPECT_GE(ticks, 1) << "a waiter never struck while the place runs were spent";
    EXPECT_LE(ticks, 15) << "a waiter struck later than its own clock allows";
    EXPECT_EQ(world.Agents->Stats().Waiting, 0u) << "a waiter that struck stayed in the line";
}

TEST(DecisionAgents, AgentsBusyWithPlaceRunsStrikeWithinTheirOwnClock)
{
    AgentWorld world;
    world.ActWherePlaced();
    float near = 0.0f;
    (void)StrikeWhenNear(world, near);
    world.Profile.DecisionSeconds = 0.2f;
    world.PlaceRuns = 4;
    const std::vector<EntityId> agents = Agents(world, 256);
    world.Step(60);
    const int ticks = TicksToStrike(world, agents, near);
    std::printf("[ time to strike ] 256 agents, 4 place runs a tick, 0.2 s decisions: every agent struck within %d ticks\n",
                ticks);
    EXPECT_GE(ticks, 1);
    EXPECT_LE(ticks, 15) << "an agent in line for a place run struck later than its own clock allows";
}

TEST(DecisionAgents, PlaceRunsServeTheAgentsWhereAFocusIsFirst)
{
    AgentWorld world;
    world.ActWherePlaced();
    world.Profile.DecisionSeconds = 0.0f;
    world.PlaceRuns = 0;
    constexpr StoragePartitionId kNeighbour{ 3 };
    constexpr StoragePartitionId kFocus{ 4 };
    world.Partitions.Add(kNeighbour);
    world.Partitions.Add(kFocus);
    std::vector<EntityId> neighbours;
    for (int i = 0; i < 4; ++i)
    {
        const EntityId agent = world.Agent();
        (void)world.Entities.MoveEntityToPartition(agent, kNeighbour);
        neighbours.push_back(agent);
    }
    world.Step(10);
    const EntityId fighter = world.Agent();
    (void)world.Entities.MoveEntityToPartition(fighter, kFocus);
    world.Step(10);
    ASSERT_EQ(world.Agents->Stats().Waiting, 5u);
    world.Entities.AddResource<FocusPartitions>().Partitions.Add(kFocus);

    world.PlaceRuns = 1;
    world.Step();
    EXPECT_TRUE(StateOf(world, fighter).HasDestination)
        << "the one run went to a neighbour that had waited longer, not to the agent where the focus is";
    for (const EntityId agent : neighbours)
        EXPECT_FALSE(StateOf(world, agent).HasDestination);
}

TEST(DecisionAgents, AWaiterLeavesTheLineWhenTheGameLetsItGoOrItsOptionIsRuledOut)
{
    AgentWorld world;
    world.ActWherePlaced();
    world.PlaceRuns = 0;
    const std::vector<EntityId> agents = Agents(world, 3);
    world.Step(30);
    ASSERT_EQ(world.Agents->Stats().Waiting, 3u);

    world.LeftAlone.push_back(agents[0]);
    world.Step();
    EXPECT_EQ(world.Agents->Stats().Waiting, 2u);

    DecisionAgent& ruledOut = *world.Entities.TryGet<DecisionAgent>(agents[1]);
    ruledOut.Unavailable = 1u;
    ruledOut.UnavailableSeconds = 10.0f;
    world.Step();
    EXPECT_EQ(world.Agents->Stats().Waiting, 1u);
    EXPECT_EQ(StateOf(world, agents[1]).Option, 1u) << world.Agents->Describe(agents[1]);
}

namespace
{
}

TEST(DecisionAgents, AProfileHostileToWhatItsSightDoesNotLookForWarnsOnceAtItsAgentsFirstDecisions)
{
    AgentWorld world;
    CapturedLog& warnings = world.Logging.AddSink<CapturedLog>();
    world.Entities.RegisterComponent<SightSensor>();
    GameplayTagRegistry& tags = world.Entities.GetResource<GameplayTagRegistry>();
    const GameplayTagId decoys = *tags.RegisterTag("test.decoy");
    world.Profile.Hostile = "test.hostile";
    world.Agents.emplace(DecisionAgents::Services{ .Assets = &world.Assets, .Log = &world.Logging.GetLogger<DecisionAgents>() },
                         DecisionHooks{ .ProfileOf = [&world](const World&, EntityId) { return &world.Profile; } });
    world.Agents->RegisterInput("eager", [&world](const DecisionMoment&) { return world.Eager; });
    for (int i = 0; i < 3; ++i)
        world.Entities.AddComponent<SightSensor>(world.Agent(), SightSensor{ .LooksFor = decoys });
    world.Step(5);
    ASSERT_EQ(warnings.Warnings().size(), 1u)
        << "a monster that can never see its target said nothing, or said it per agent";
    EXPECT_NE(warnings.Warnings().front().find("test.decoy"), std::string::npos);

    AgentWorld seeing;
    CapturedLog& quiet = seeing.Logging.AddSink<CapturedLog>();
    seeing.Entities.RegisterComponent<SightSensor>();
    const GameplayTagId hostile = seeing.Entities.GetResource<GameplayTagRegistry>().FindTag("test.hostile");
    seeing.Profile.Hostile = "test.hostile";
    seeing.Agents.emplace(DecisionAgents::Services{ .Assets = &seeing.Assets, .Log = &seeing.Logging.GetLogger<DecisionAgents>() },
                          DecisionHooks{ .ProfileOf = [&seeing](const World&, EntityId) { return &seeing.Profile; } });
    seeing.Agents->RegisterInput("eager", [&seeing](const DecisionMoment&) { return seeing.Eager; });
    seeing.Entities.AddComponent<SightSensor>(seeing.Agent(), SightSensor{ .LooksFor = hostile });
    seeing.Step(5);
    EXPECT_TRUE(quiet.Warnings().empty());
}
