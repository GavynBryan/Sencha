// A decision agent chooses a tactic on its own clock, requests the
// tactic's ability, and changes its mind when an answer does, with no game.

#include "DecisionAgentWorld.h"

#include <core/serialization/JsonArchive.h>
#include <gameplay_tags/GameplayTagContainer.h>
#include <logic/Claims.h>
#include <perception/PerceptionFrame.h>
#include <perception/PerceptionVocabulary.h>
#include <spatial/sight/SightComponents.h>
#include <world/FocusPartitions.h>
#include <world/serialization/ComponentSerializer.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdio>
#include <format>
#include <iterator>
#include <span>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

TEST(DecisionAgents, ChoosesATacticAndRequestsItsAbility)
{
    DecisionAgentWorld world;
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

TEST(DecisionAgents, AnAnswerThatChangesChangesItsMind)
{
    DecisionAgentWorld world;
    const EntityId agent = world.Agent();
    world.Step(60);
    ASSERT_EQ(world.Entities.TryGet<DecisionAgent>(agent)->Option, 0u) << world.Agents->Describe(agent);
    world.Mood.Eager = 0.0f;
    world.Step(60);
    EXPECT_EQ(world.Entities.TryGet<DecisionAgent>(agent)->Option, 1u) << world.Agents->Describe(agent);
    EXPECT_NE(world.Agents->Describe(agent).find("act: disqualified by test.eager"), std::string::npos);
}

TEST(DecisionAgents, AProfileLoadedAgainAtTheSameAddressIsDecidedByAfresh)
{
    DecisionAgentWorld world;
    const EntityId agent = world.Agent();
    world.Step(60);
    ASSERT_EQ(world.Entities.TryGet<DecisionAgent>(agent)->Running, world.Act) << world.Agents->Describe(agent);

    world.Profile.Tactics.erase(world.Profile.Tactics.begin());
    const EntityId another = world.Agent();
    world.Step(60);
    EXPECT_EQ(world.Entities.TryGet<DecisionAgent>(another)->Running, world.Idle) << world.Agents->Describe(another);
}

TEST(DecisionAgents, DecidesOnlyAsOftenAsItsProfileSays)
{
    DecisionAgentWorld world;
    world.Profile.DecisionSeconds = 1.0f;
    const EntityId agent = world.Agent();
    world.Step(60);
    const std::uint32_t inASecond = world.Entities.TryGet<DecisionAgent>(agent)->Decisions;
    EXPECT_GE(inASecond, 1u);
    EXPECT_LE(inASecond, 2u);
}

namespace
{
    EntityId Loaded(DecisionAgentWorld& world, const DecisionAgent& saved)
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

    void FollowLastSeen(DecisionAgentWorld& world)
    {
        world.Profile.Hostile = "test.hostile";
        world.ActAlso(R"(, "to_last_seen": true)");
    }
}

TEST(DecisionAgents, AnAgentEngagedWhenSavedHeadsForItsLastContactAfterALoadAndTakesItsTargetAgain)
{
    DecisionAgentWorld world;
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
    DecisionAgentWorld world;
    FollowLastSeen(world);
    const EntityId agent = Loaded(world, DecisionAgent{});
    world.Step(60);
    const DecisionAgent& state = *world.Entities.TryGet<DecisionAgent>(agent);
    EXPECT_FALSE(state.Engaged);
    EXPECT_FALSE(state.HasDestination) << world.Agents->Describe(agent);
}

namespace
{
    // "act" holds a place in a claim sized to `share` of the squad.
    void ClaimAct(DecisionAgentWorld& world, float share)
    {
        GameplayTagRegistry& tags = world.Entities.GetResource<GameplayTagRegistry>();
        (void)tags.RegisterTag("test.claim.act");
        world.Entities.AddResource<ClaimBoard>();
        world.ActAlso(std::format(R"(, "claim": {{ "tag": "test.claim.act", "count": 0, "share": {} }})", share));
    }
}

TEST(DecisionAgents, AShareIsOfTheAgentsInTheGroupAndNoOneElse)
{
    DecisionAgentWorld world;
    world.Profile.DecisionSeconds = 0.0f;
    ClaimAct(world, 0.5f);
    const std::vector<EntityId> agents = SquadAgents(world, 16);
    for (int i = 0; i < 4; ++i)
        (void)world.Agent();
    world.Step(30);
    EXPECT_EQ(Acting(world, agents), 8);
}

TEST(DecisionAgents, NothingLimitsAClaimOfAgentsInNoGroup)
{
    DecisionAgentWorld world;
    ClaimAct(world, 0.5f);
    const std::vector<EntityId> agents{ world.Agent(), world.Agent(), world.Agent() };
    world.Step(30);
    EXPECT_EQ(Acting(world, agents), 3);
}

TEST(DecisionAgents, AGroupCountsOnlyItsMembersWhereThePassThinks)
{
    DecisionAgentWorld world;
    ClaimAct(world, 0.5f);
    const std::vector<EntityId> agents = SquadAgents(world, 4);
    constexpr StoragePartitionId kAsleep{ 6 };
    for (const EntityId frozen : SquadAgents(world, 4))
        world.Entities.MoveEntityToPartition(frozen, kAsleep);
    world.Step(30);
    EXPECT_EQ(Acting(world, agents), 2) << "the claim's share grew with members that cannot move";
}

TEST(DecisionAgents, AClaimSharedByTheGroupGrowsWithItFromOnePassToTheNext)
{
    DecisionAgentWorld world;
    ClaimAct(world, 0.5f);
    const std::vector<EntityId> agents = SquadAgents(world, 2);
    world.Step(30);
    ASSERT_EQ(Acting(world, agents), 1) << world.Agents->Describe(agents[1]);
    std::vector<EntityId> all = agents;
    std::ranges::copy(SquadAgents(world, 2), std::back_inserter(all));
    world.Step(30);
    EXPECT_EQ(Acting(world, all), 2) << world.Agents->Describe(agents[1]);
}

namespace
{
    std::vector<EntityId> Agents(DecisionAgentWorld& world, int count)
    {
        std::vector<EntityId> agents;
        for (int i = 0; i < count; ++i)
            agents.push_back(world.Agent());
        return agents;
    }
}

TEST(DecisionAgents, PlaceRunsGoToWhoeverHasWaitedLongestSoNoAgentStarves)
{
    DecisionAgentWorld world;
    world.ActWherePlaced();
    world.Profile.DecisionSeconds = 0.0f;
    world.PlaceRuns = 1;
    const std::vector<EntityId> agents = Agents(world, 8);
    world.Step(30);
    float longest = 0.0f;
    for (int tick = 0; tick < 60; ++tick)
    {
        world.Step();
        longest = std::max(longest, world.StateOf(agents.back()).DestinationSeconds);
    }
    for (const EntityId agent : agents)
        EXPECT_TRUE(world.StateOf(agent).HasDestination) << world.Agents->Describe(agent);
    EXPECT_LE(longest, 9.5f / 60.0f) << "eight in line and one run a tick: a turn comes round within nine ticks";
}

TEST(DecisionAgents, OptionsSharingAPlaceEachGiveItsParametersTheirOwnValues)
{
    DecisionAgentWorld world;
    world.ActWherePlaced(R"({
        "parameters": [ { "key": "away", "default": 3 } ],
        "generators": [ { "generator": "candidates.generator.ring",
                          "arguments": { "points_per_ring": 1, "outer_radius": { "param": "away" }, "project": false } } ],
        "selection": { "mode": "best" } })",
                         R"(, "position_parameters": [ { "key": "away", "value": 6 } ])");
    world.IdleAlso(std::format(R"(, "position": "{}")", kDecisionPlacePath));
    world.Profile.DecisionSeconds = 0.0f;
    const EntityId agent = world.Agent();
    const auto away = [&] {
        world.Step(3);
        EXPECT_TRUE(world.StateOf(agent).HasDestination) << world.Agents->Describe(agent);
        return world.StateOf(agent).Destination.Magnitude();
    };
    EXPECT_NEAR(away(), 6.0f, 1e-3f);
    world.Mood.Eager = 0.0f;
    EXPECT_NEAR(away(), 3.0f, 1e-3f) << "the option that gives none has the default";
}

TEST(DecisionAgents, AParameterThePlaceDoesNotDeclareIsReportedWithThePlace)
{
    DecisionAgentWorld world;
    world.ActWherePlaced(kWhereItStands, R"(, "position_parameters": [ { "key": "away", "value": 6 } ])");
    const EntityId agent = world.Agent();
    world.Step(3);
    EXPECT_FALSE(world.StateOf(agent).HasDestination);
    EXPECT_EQ(world.Log.Count("Decision place 'asset://data/test/here.sdata' (away 6) did not bind: parameter 'away' is not declared"),
              1u);
}

TEST(DecisionAgents, ATickStartsFewerPlaceRunsTheMoreEachOneWeighs)
{
    const auto runsInOneTick = [](std::string_view evaluation, std::uint32_t allowed) {
        DecisionAgentWorld world;
        world.ActWherePlaced(evaluation);
        world.Profile.DecisionSeconds = 0.0f;
        world.PlaceRuns = allowed;
        (void)Agents(world, 6);
        world.Step();
        return 6 - static_cast<int>(world.Agents->Stats().PlaceWaits);
    };
    // Weighs as much as three and a half runs of kWhereItStands.
    constexpr std::string_view kRingOf128 = R"({
        "generators": [{ "generator": "candidates.generator.ring", "arguments": { "points_per_ring": 128, "outer_radius": 5 } }],
        "selection": { "mode": "best" } })";
    constexpr std::string_view kNowhere = R"({
        "slots": [{ "name": "contact", "query": "decision.contact_ahead", "required": false }],
        "generators": [{ "generator": "candidates.generator.points", "arguments": { "slot": "contact" } }],
        "selection": { "mode": "best" } })";
    EXPECT_EQ(runsInOneTick(kWhereItStands, 3), 3);
    EXPECT_EQ(runsInOneTick(kRingOf128, 3), 1);
    EXPECT_EQ(runsInOneTick(kRingOf128, 4), 2) << "the last run may go over";
    EXPECT_EQ(runsInOneTick(kRingOf128, 1), 1) << "a run dearer than a whole tick's work still gets its turn";
    EXPECT_LE(runsInOneTick(kNowhere, 1), 2) << "a run that finds no place to weigh still spends its start";
}

TEST(DecisionAgents, AgentsWhoseProfileComesLateDecideAStaggerApart)
{
    DecisionAgentWorld world;
    world.ProfileLoaded = false;
    (void)Agents(world, 60);
    world.Step(10);
    world.ProfileLoaded = true;
    std::uint64_t most = 0;
    for (int tick = 0; tick < 60; ++tick)
    {
        const std::uint64_t before = world.Agents->Stats().Decisions;
        world.Step();
        most = std::max(most, world.Agents->Stats().Decisions - before);
    }
    EXPECT_GT(world.Agents->Stats().Decisions, 0u);
    EXPECT_LE(most, 7u) << "60 agents over the 15 ticks of a period";
}

TEST(DecisionAgents, AnOptionIsNamedFromTheProfileAtAnAddressAsItIsNow)
{
    DecisionAgentWorld world;
    EXPECT_EQ(world.Agents->OptionAt(world.Entities, world.Profile, 0).Name, "act");
    world.Profile.Tactics[0].Tactic = "asset://data/test/nowhere.sdata";
    EXPECT_EQ(world.Agents->OptionAt(world.Entities, world.Profile, 0).Name, "") << "found by what it holds, not by where it is";
}

TEST(DecisionAgents, AGroupReleasedFromAHoldDecidesAtOnceThenAStaggerApart)
{
    DecisionAgentWorld world;
    const std::vector<EntityId> agents = Agents(world, 60);
    const auto mostInATick = [&] {
        std::uint64_t most = 0;
        for (int tick = 0; tick < 60; ++tick)
        {
            const std::uint64_t before = world.Agents->Stats().Decisions;
            world.Step();
            most = std::max(most, world.Agents->Stats().Decisions - before);
        }
        return most;
    };
    world.Step(30);
    const std::uint64_t usual = mostInATick();
    ASSERT_LT(usual, agents.size() / 2);

    world.HoldEveryone = true;
    const std::uint64_t decided = world.Agents->Stats().Decisions;
    world.Step(120);
    EXPECT_EQ(world.Agents->Stats().Decisions, decided);
    world.HoldEveryone = false;
    world.Step();
    EXPECT_EQ(world.Agents->Stats().Decisions, decided + agents.size()) << "one held past its time waits no longer";
    EXPECT_LE(mostInATick(), usual + 1) << "the group stayed in step";
}

TEST(DecisionAgents, AnAgentWaitingForAPlaceRunDecidesOnlyOnItsOwnClockAndKeepsItsTurn)
{
    DecisionAgentWorld world;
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
    AbilityId StrikeWhenNear(DecisionAgentWorld& world)
    {
        constexpr std::string_view tactic = "asset://data/test/strike.sdata";
        world.AddAbilityFile(kStrike);
        world.AddDataFile(tactic, "decision.tactic", R"({ "ability": "asset://abilities/test/strike.sdata",
            "needs": [ { "query": "test.near", "require": { "min": 1 } } ] })");
        const AbilityId strike = world.Entities.GetResource<AbilityRegistry>().Define(kStrike, AbilityDefinition{});
        world.Granted.push_back(strike);
        world.Profile.Tactics.insert(world.Profile.Tactics.begin(),
                                     DecisionTacticUse{ .Name = "strike", .Tactic = std::string(tactic) });
        return strike;
    }

    // Ticks from the target coming near until every agent has chosen to strike; -1 for one that never did.
    int TicksToStrike(DecisionAgentWorld& world, const std::vector<EntityId>& agents)
    {
        world.Mood.Near = 1.0f;
        for (int tick = 1; tick <= 240; ++tick)
        {
            world.Step();
            if (std::ranges::all_of(agents, [&](EntityId agent) { return world.StateOf(agent).Option == 0u; }))
                return tick;
        }
        return -1;
    }
}

TEST(DecisionAgents, AWaiterTakesAnOptionThatNeedsNoPlaceOnItsOwnClockAndLeavesTheLine)
{
    DecisionAgentWorld world;
    world.ActWherePlaced();
    (void)StrikeWhenNear(world);
    world.Profile.DecisionSeconds = 0.2f;
    world.PlaceRuns = 0;
    const std::vector<EntityId> agents = Agents(world, 4);
    world.Step(30);
    ASSERT_EQ(world.Agents->Stats().Waiting, 4u);

    const int ticks = TicksToStrike(world, agents);
    EXPECT_GE(ticks, 1) << "a waiter never struck while the place runs were spent";
    EXPECT_LE(ticks, 15) << "a waiter struck later than its own clock allows";
    EXPECT_EQ(world.Agents->Stats().Waiting, 0u) << "a waiter that struck stayed in the line";
}

TEST(DecisionAgents, AgentsBusyWithPlaceRunsStrikeWithinTheirOwnClock)
{
    DecisionAgentWorld world;
    world.ActWherePlaced();
    (void)StrikeWhenNear(world);
    world.Profile.DecisionSeconds = 0.2f;
    world.PlaceRuns = 4;
    const std::vector<EntityId> agents = Agents(world, 256);
    world.Step(60);
    const int ticks = TicksToStrike(world, agents);
    std::printf("[ time to strike ] 256 agents, 4 place runs a tick, 0.2 s decisions: every agent struck within %d ticks\n",
                ticks);
    EXPECT_GE(ticks, 1);
    EXPECT_LE(ticks, 15) << "an agent in line for a place run struck later than its own clock allows";
}

TEST(DecisionAgents, PlaceRunsServeTheAgentsWhereAFocusIsFirst)
{
    DecisionAgentWorld world;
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
    EXPECT_TRUE(world.StateOf(fighter).HasDestination)
        << "the one run went to a neighbour that had waited longer, not to the agent where the focus is";
    for (const EntityId agent : neighbours)
        EXPECT_FALSE(world.StateOf(agent).HasDestination);
}

TEST(DecisionAgents, AWaiterLeavesTheLineWhenTheGameLetsItGoOrItsOptionIsRuledOut)
{
    DecisionAgentWorld world;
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
    EXPECT_EQ(world.StateOf(agents[1]).Option, 1u) << world.Agents->Describe(agents[1]);
}

TEST(DecisionAgents, AProfileHostileToWhatItsSightDoesNotLookForWarnsOnceAtItsAgentsFirstDecisions)
{
    DecisionAgentWorld world;
    world.Entities.RegisterComponent<SightSensor>();
    const GameplayTagId decoys = *world.Entities.GetResource<GameplayTagRegistry>().RegisterTag("test.decoy");
    world.Profile.Hostile = "test.hostile";
    for (int i = 0; i < 3; ++i)
        world.Entities.AddComponent<SightSensor>(world.Agent(), SightSensor{ .LooksFor = decoys });
    world.Step(5);
    ASSERT_EQ(world.Log.Warnings().size(), 1u)
        << "a monster that can never see its target said nothing, or said it per agent";
    EXPECT_NE(world.Log.Warnings().front().find("test.decoy"), std::string::npos);

    DecisionAgentWorld seeing;
    seeing.Entities.RegisterComponent<SightSensor>();
    const GameplayTagId hostile = seeing.Entities.GetResource<GameplayTagRegistry>().FindTag("test.hostile");
    seeing.Profile.Hostile = "test.hostile";
    seeing.Entities.AddComponent<SightSensor>(seeing.Agent(), SightSensor{ .LooksFor = hostile });
    seeing.Step(5);
    EXPECT_TRUE(seeing.Log.Warnings().empty());
}

TEST(DecisionAgents, HowLongItsTargetHasNotSeenItIsReadFromTheTargetsOwnEyes)
{
    DecisionAgentWorld world;
    world.Profile.Hostile = "test.hostile";
    world.Profile.DecisionSeconds = 0.0f;
    const PerceptionSenses senses = EnsurePerceptionSenses(world.Entities);
    PerceptionFrame& frame = world.Entities.AddResource<PerceptionFrame>();
    const EntityId target = world.Entities.CreateEntity();
    GameplayTagContainer tags;
    (void)tags.Grant(world.Entities.GetResource<GameplayTagRegistry>().FindTag("test.hostile"));
    world.Entities.AddComponent<GameplayTagContainer>(target, tags);
    const auto hunting = [&] {
        const EntityId agent = world.Agent();
        ObservationMemory& memory = *world.Entities.TryGet<ObservationMemory>(agent);
        memory.Entries[0].Subject = target;
        memory.Count = 1;
        return agent;
    };
    const EntityId watched = hunting();
    const EntityId behind = hunting();
    world.Step(3);
    EXPECT_GE(world.Decisions.SecondsUnseenByTarget(watched).value_or(0.0f), 1000.0f) << "nobody has looked";

    frame.Begin(1);
    frame.BeginScan(target, senses.Sight);
    frame.Add(watched, Vec3d::Zero(), 1.0f);
    frame.EndScan(ScanCoverage::Complete);
    frame.Publish();
    world.Step();
    EXPECT_FLOAT_EQ(world.Decisions.SecondsUnseenByTarget(watched).value_or(-1.0f), 0.0f);
    EXPECT_GE(world.Decisions.SecondsUnseenByTarget(behind).value_or(0.0f), 1000.0f);

    frame.Begin(2);
    frame.Publish();
    world.Step(30);
    EXPECT_NEAR(world.Decisions.SecondsUnseenByTarget(watched).value_or(0.0f), 0.5f, 0.02f);
}

TEST(DecisionAgents, APlaceAMemberReachedIsItsWholeGroupsForHalfAMinute)
{
    DecisionAgentWorld world;
    (void)world.Entities.GetResource<GameplayTagRegistry>().RegisterTag(kSquad);
    world.ActWherePlaced(kWhereItStands, R"(, "marks_visited": true)");
    world.Profile.DecisionSeconds = 0.0f;
    const std::vector<EntityId> squad = SquadAgents(world, 2);
    world.LeftAlone = { squad[1] };
    EXPECT_TRUE(world.Decisions.Visited(squad[1])->empty());
    world.Step(3);
    EXPECT_FALSE(world.Decisions.Visited(squad[1])->empty()) << "the other stands where its place is";
    world.Mood.Eager = 0.0f;
    world.Step(31 * 60);
    EXPECT_TRUE(world.Decisions.Visited(squad[1])->empty());
}

TEST(DecisionAgents, HowLongItsOptionHasRunStartsAgainWithAnotherOption)
{
    DecisionAgentWorld world;
    world.Profile.DecisionSeconds = 0.0f;
    world.LetAbilitiesLast();
    const EntityId agent = world.Agent();
    world.StepWithAbilities(60);
    EXPECT_NEAR(world.Decisions.OptionSeconds(agent).value_or(0.0f), 1.0f, 0.05f);
    world.Mood.Eager = 0.0f;
    world.StepWithAbilities(2);
    EXPECT_LT(world.Decisions.OptionSeconds(agent).value_or(1.0f), 0.1f);
}

TEST(DecisionAgents, AnEditOfItsProfileDoesNotRestartWhatItRuns)
{
    DecisionAgentWorld world;
    world.LetAbilitiesLast();
    const EntityId agent = world.Agent();
    world.StepWithAbilities(60);
    world.Profile.DecisionSeconds = 0.1f;
    world.StepWithAbilities(30);
    EXPECT_GT(world.StateOf(agent).OptionSeconds, 1.0f) << world.Agents->Describe(agent);

    std::swap(world.Profile.Tactics[0].Tactic, world.Profile.Tactics[1].Tactic);
    world.StepWithAbilities(10);
    EXPECT_EQ(world.StateOf(agent).Running, world.Idle) << "it went on with what \"act\" no longer runs: "
                                                       << world.Agents->Describe(agent);
}

namespace
{
    constexpr std::string_view kOneMayAct = R"(, "claim": { "tag": "test.claim.act", "count": 1 })";
    constexpr std::string_view kIdleSomewhere = R"(, "position": "asset://data/test/here.sdata")";
}

TEST(DecisionAgents, AClaimIsHeldForAsLongAsWhatItCoversRuns)
{
    constexpr std::string_view nowhere = R"({
        "slots": [{ "name": "contact", "query": "decision.contact_ahead", "required": false }],
        "generators": [{ "generator": "candidates.generator.points", "arguments": { "slot": "contact" } }],
        "selection": { "mode": "best" } })";
    for (const auto& [next, places, runs] : { std::tuple{ "finds nowhere to go", nowhere, 8u },
                                              std::tuple{ "waits for a place run", kWhereItStands, 0u } })
    {
        SCOPED_TRACE(next);
        DecisionAgentWorld world;
        GameplayTagRegistry& tags = world.Entities.GetResource<GameplayTagRegistry>();
        const GameplayTagId claim = tags.RegisterTag("test.claim.act").value();
        const ClaimBoard& board = world.Entities.AddResource<ClaimBoard>();
        world.LetAbilitiesLast();
        world.ActAlso(kOneMayAct);
        world.IdleAlso(kIdleSomewhere);
        world.RunPlaces(places);
        world.PlaceRuns = runs;
        const EntityId agent = SquadAgents(world, 1).front();
        world.StepWithAbilities(30);
        ASSERT_TRUE(IsAbilityLive(world.Entities, agent, world.Act)) << world.Agents->Describe(agent);

        world.Mood.Eager = 0.0f;
        for (int tick = 0; tick < 30; ++tick)
        {
            world.StepWithAbilities(1);
            ASSERT_EQ(board.Holds(tags.FindTag(kSquad), claim, agent),
                      IsAbilityLive(world.Entities, agent, world.Act))
                << "tick " << tick << ": " << world.Agents->Describe(agent);
        }
    }
}

TEST(DecisionAgents, AnEditThatDropsWhatAnAgentRunsStopsItAndFreesItsClaim)
{
    DecisionAgentWorld world;
    GameplayTagRegistry& tags = world.Entities.GetResource<GameplayTagRegistry>();
    const GameplayTagId claim = tags.RegisterTag("test.claim.act").value();
    const ClaimBoard& board = world.Entities.AddResource<ClaimBoard>();
    world.LetAbilitiesLast();
    world.ActAlso(kOneMayAct);
    world.IdleAlso(kIdleSomewhere);
    world.RunPlaces(kWhereItStands);
    world.PlaceRuns = 0;
    const EntityId agent = SquadAgents(world, 1).front();
    world.StepWithAbilities(30);
    ASSERT_TRUE(IsAbilityLive(world.Entities, agent, world.Act)) << world.Agents->Describe(agent);

    world.Mood.Eager = 0.0f;
    world.Profile.Tactics.erase(world.Profile.Tactics.begin());
    world.StepWithAbilities(30);
    EXPECT_FALSE(IsAbilityLive(world.Entities, agent, world.Act)) << world.Agents->Describe(agent);
    EXPECT_FALSE(board.Holds(tags.FindTag(kSquad), claim, agent));
}

TEST(DecisionAgents, TheGameIsToldWhenAnAgentStopsForWantOfAnythingToDo)
{
    DecisionAgentWorld world;
    world.Profile.DecisionSeconds = 0.0f;
    world.Profile.Tactics.pop_back();
    world.LetAbilitiesLast();
    const EntityId agent = world.Agent();
    world.StepWithAbilities(2);
    ASSERT_EQ(world.StateOf(agent).Running, world.Act);
    EXPECT_TRUE(world.Stopped.empty());

    world.Mood.Eager = 0.0f;
    world.StepWithAbilities(1);
    EXPECT_EQ(world.Stopped, std::vector<EntityId>{ agent });
    EXPECT_FALSE(world.StateOf(agent).Running.IsValid());
}

TEST(DecisionAgents, ItHasArrivedOnceItStandsNearWhereItsOptionSentIt)
{
    DecisionAgentWorld world;
    const EntityId agent = world.Agent();
    EXPECT_EQ(world.Decisions.Arrived(agent), false) << "it was sent nowhere";
    DecisionAgent& decision = *world.Entities.TryGet<DecisionAgent>(agent);
    decision.HasDestination = true;
    decision.Destination = Vec3d(3.0f, 8.0f, 0.0f);
    EXPECT_EQ(world.Decisions.Arrived(agent), false);
    EXPECT_EQ(world.Decisions.Arrived(agent, 3.5f), true) << "height does not keep it away";
    decision.Destination = Vec3d(1.5f, 0.0f, 0.0f);
    EXPECT_EQ(world.Decisions.Arrived(agent), true);
    EXPECT_FALSE(world.Decisions.Arrived(world.Entities.CreateEntity()).has_value());
}

TEST(DecisionAgents, OneWhoseTimeIsStoppedDecidesNothingUntilItRunsAgain)
{
    DecisionAgentWorld world;
    const EntityId agent = world.Agent();
    world.Step(60);
    world.Entities.TryGet<ActorTime>(agent)->ScaleQ16 = 0;
    world.Mood.Eager = 0.0f;
    const DecisionAgent before = world.StateOf(agent);
    world.Step(120);
    EXPECT_EQ(world.StateOf(agent).Decisions, before.Decisions);
    EXPECT_EQ(world.StateOf(agent).OptionSeconds, before.OptionSeconds);

    world.Entities.TryGet<ActorTime>(agent)->ScaleQ16 = kActorTimeOne;
    world.Step(60);
    EXPECT_EQ(world.StateOf(agent).Option, 1u) << world.Agents->Describe(agent);
}
