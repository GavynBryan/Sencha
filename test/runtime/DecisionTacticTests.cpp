// A tactic is written once and used by any agent, which says when it wants it and what to change;
// an edit of its file reaches an agent that is running it.

#include "DecisionAgentWorld.h"

#include <core/composition/JsonComposition.h>
#include <logic/Claims.h>
#include <logic/decision/DecisionTactic.h>

#include <gtest/gtest.h>

#include <format>
#include <string>
#include <string_view>
#include <vector>

namespace
{
    constexpr std::string_view kRush = "asset://data/test/rush.sdata";
    constexpr std::string_view kRest = "asset://data/test/rest.sdata";

    constexpr std::string_view kRushTactic = R"({
        "parameters": [ { "key": "least_eager", "default": 1 }, { "key": "most", "default": 1 } ],
        "ability": "asset://abilities/test/act.sdata",
        "claim": { "tag": "test.claim.rush", "count": { "param": "most" } },
        "tags": ["test.attack"],
        "needs": [ { "query": "test.eager", "require": { "min": { "param": "least_eager" } } } ] })";
    constexpr std::string_view kRestTactic = R"({ "ability": "asset://abilities/test/idle.sdata" })";

    constexpr std::string_view kRushOrRest = R"({
        "name": "brute", "hostile": "test.hostile",
        "tactics": [
            { "name": "rush", "tactic": "asset://data/test/rush.sdata", "prefers": [ { "query": "test.near", "score": { "weight": 2,
              "curve": { "shape": "linear", "low": 0, "high": 1 } } } ] },
            { "name": "rest", "tactic": "asset://data/test/rest.sdata", "prefers": [ { "query": "test.near", "score": { "weight": 1,
              "curve": { "shape": "linear", "direction": "falling", "low": 0, "high": 1 } } } ] } ] })";

    // Two tactics: "rush" while near and eager, "rest" while far.
    struct TacticWorld : DecisionAgentWorld
    {
        explicit TacticWorld(std::string_view profile = kRushOrRest, std::string_view rush = kRushTactic)
        {
            GameplayTagRegistry& tags = Entities.GetResource<GameplayTagRegistry>();
            Attack = *tags.RegisterTag("test.attack");
            (void)tags.RegisterTag("test.claim.rush");
            Entities.AddResource<ClaimBoard>();
            AddDataFile(kRush, "decision.tactic", rush);
            AddDataFile(kRest, "decision.tactic", kRestTactic);
            const std::string error = ReadProfile(profile, Profile);
            EXPECT_EQ(error, "");
            Mood.Near = 1.0f;
        }

        GameplayTagId Attack;
    };

    struct Compiled
    {
        bool Ok = false;
        DecisionTactic Tactic;
        std::string Errors;
        std::vector<AssetRef> Dependencies;
    };

    Compiled Compile(std::string_view json, const std::vector<AuthoredParameterValue>& given = {})
    {
        Compiled out;
        std::vector<std::string> errors;
        out.Ok = CompileDecisionTactic(*JsonParse(json), given, out.Tactic, errors, &out.Dependencies);
        for (const std::string& error : errors)
            out.Errors += error + "\n";
        return out;
    }

    void ExpectRefused(std::string_view json, std::string_view why, const std::vector<AuthoredParameterValue>& given = {})
    {
        const Compiled compiled = Compile(json, given);
        EXPECT_FALSE(compiled.Ok) << json;
        EXPECT_NE(compiled.Errors.find(why), std::string::npos) << compiled.Errors;
    }

    void ExpectProfileRefused(std::string_view json, std::string_view why)
    {
        DecisionProfile profile;
        const std::string error = ReadProfile(json, profile);
        EXPECT_NE(error.find(why), std::string::npos) << error;
    }
}

TEST(DecisionTactics, ATacticTakesTheValuesAnAgentGivesItsParameters)
{
    const Compiled plain = Compile(kRushTactic);
    ASSERT_TRUE(plain.Ok) << plain.Errors;
    EXPECT_EQ(plain.Tactic.Needs.front().Consideration.Rule.Bounds.Min, 1.0);
    EXPECT_EQ(plain.Tactic.Action.Claim.Count, 1u);

    const Compiled given = Compile(kRushTactic, { { .Key = "least_eager", .Value = 0.5 }, { .Key = "most", .Value = 3.0 } });
    ASSERT_TRUE(given.Ok) << given.Errors;
    EXPECT_EQ(given.Tactic.Needs.front().Consideration.Rule.Bounds.Min, 0.5);
    EXPECT_EQ(given.Tactic.Action.Claim.Count, 3u);
}

TEST(DecisionTactics, ATacticLoadsTheAbilityAndPlaceItNames)
{
    const Compiled compiled = Compile(R"({ "ability": "asset://abilities/test/act.sdata", "position": "asset://data/test/here.sdata" })");
    ASSERT_TRUE(compiled.Ok) << compiled.Errors;
    ASSERT_EQ(compiled.Dependencies.size(), 2u);
    EXPECT_EQ(compiled.Dependencies.back().Path, kDecisionPlacePath);
}

TEST(DecisionTactics, ATacticThatDoesNotFitSaysWhy)
{
    const auto needing = [](std::string_view need) {
        return std::format(R"({{ "ability": "asset://abilities/test/act.sdata", "needs": [ {} ] }})", need);
    };
    ExpectRefused(kRushTactic, "parameter 'most_of_all' is not declared", { { .Key = "most_of_all", .Value = 1.0 } });
    ExpectRefused(kRushTactic, "(set by 'most')", { { .Key = "most", .Value = -1.0 } });
    ExpectRefused(needing(R"({ "query": "test.near", "score": { "weight": 1 } })"), "need 'test.near' is a score");
    ExpectRefused(needing(R"({ "query": "test.near", "requires": { "min": 1 } })"), "$.needs[0].requires");
    ExpectRefused(needing(R"({ "query": "test.near", "entities": { "agent": "tagret" }, "require": { "min": 1 } })"),
                  "$.data.needs[0]: 'test.near': 'tagret' is not an entity it can ask about");
    ExpectRefused(R"({ "ability": "asset://abilities/test/act.sdata", "position": "asset://data/test/here.sdata", "to_last_seen": true })",
                  "it goes both to a chosen place and to the last seen one");
    ExpectRefused(R"({ "ability": "asset://abilities/test/act.sdata", "postion": "asset://data/test/here.sdata" })", "$.postion");
    EXPECT_TRUE(Compile(needing(R"({ "query": "test.near", "arguments": { "anything": 2 }, "require": { "min": 1 } })")).Ok)
        << "a query's own arguments are checked against the query, when the tactic binds";
}

TEST(DecisionTactics, AProfileThatDoesNotFitSaysWhy)
{
    const auto listing = [](std::string_view tactics) {
        return std::format(R"({{ "name": "brute", "hostile": "test.hostile", "tactics": [ {} ] }})", tactics);
    };
    constexpr std::string_view rush = R"({ "name": "rush", "tactic": "asset://data/test/rush.sdata" })";
    ExpectProfileRefused(R"({ "hostile": "test.hostile", "name": "brute" })", "it chooses from 'states' or from 'tactics'");
    ExpectProfileRefused(R"({ "hostile": "test.hostile", "name": "", "tactics": [ { "name": "rush", "tactic": "asset://data/test/rush.sdata" } ] })",
                         "it needs a 'name'");
    ExpectProfileRefused(R"({ "hostile": "test.hostile", "name": "brute", "table": "asset://data/test/choose.sdata" })", "$.table");
    ExpectProfileRefused(listing(std::format("{}, {}", rush, rush)), "$.tactics[1].name");
    ExpectProfileRefused(listing(R"({ "name": "rush", "tactic": "asset://data/test/rush.sdata",
                                      "prefers": [ { "query": "test.near", "require": { "min": 1 } } ] })"),
                         "preference 'test.near' only passes or fails");
}

TEST(DecisionTactics, AProfileListsSixtyFourTacticsAtMost)
{
    const auto listing = [](std::uint32_t count) {
        std::string tactics;
        for (std::uint32_t index = 0; index < count; ++index)
            tactics += std::format(R"({}{{ "name": "t{}", "tactic": "asset://data/test/rush.sdata" }})", index == 0 ? "" : ",", index);
        return std::format(R"({{ "name": "brute", "hostile": "test.hostile", "tactics": [ {} ] }})", tactics);
    };
    DecisionProfile profile;
    EXPECT_EQ(ReadProfile(listing(kMaxSelectionOptions), profile), "");
    ExpectProfileRefused(listing(kMaxSelectionOptions + 1), "at most 64 tactics");
}

TEST(DecisionTactics, AnAgentChoosesTheTacticItPrefersOfThoseItsNeedsAllow)
{
    TacticWorld world;
    const EntityId agent = world.Agent();
    world.Step(30);
    EXPECT_EQ(world.StateOf(agent).Running, world.Act) << world.Agents->Describe(agent);

    world.Mood.Near = 0.0f;
    world.Step(30);
    EXPECT_EQ(world.StateOf(agent).Running, world.Idle) << world.Agents->Describe(agent);

    world.Mood = { .Eager = 0.0f, .Near = 1.0f };
    world.Step(30);
    EXPECT_EQ(world.StateOf(agent).Running, world.Idle) << "a tactic was taken without what it needs: " << world.Agents->Describe(agent);
    EXPECT_NE(world.Agents->Describe(agent).find("Decision profile 'brute'"), std::string::npos) << world.Agents->Describe(agent);
    EXPECT_TRUE(world.Log.Errors().empty()) << world.Log.Errors().front();
}

TEST(DecisionTactics, TheGameHearsTheTacticsNameAndTags)
{
    TacticWorld world;
    const DecisionOption rush = world.Agents->OptionAt(world.Entities, world.Profile, 0);
    EXPECT_EQ(rush.Name, "rush");
    ASSERT_EQ(rush.Tags.size(), 1u);
    EXPECT_EQ(rush.Tags.front(), world.Attack);
    EXPECT_TRUE(world.Agents->OptionAt(world.Entities, world.Profile, 1).Tags.empty());
    EXPECT_EQ(world.Agents->OptionAt(world.Entities, world.Profile, 2).Name, "");
}

TEST(DecisionTactics, TwoAgentsGiveOneTacticDifferentValues)
{
    TacticWorld world;
    DecisionProfile braver = world.Profile;
    braver.Name = "braver";
    braver.Tactics.front().Parameters = { { .Key = "least_eager", .Value = 0.25 } };
    world.Mood.Eager = 0.5f;
    const EntityId agent = world.Agent();
    world.Step(30);
    EXPECT_EQ(world.StateOf(agent).Running, world.Idle) << world.Agents->Describe(agent);
    world.Profile = braver;
    world.Step(30);
    EXPECT_EQ(world.StateOf(agent).Running, world.Act) << world.Agents->Describe(agent);
}

TEST(DecisionTactics, AnEditedTacticIsUsedAsItIsNow)
{
    TacticWorld world;
    const EntityId agent = world.Agent();
    world.Step(30);
    ASSERT_EQ(world.StateOf(agent).Running, world.Act) << world.Agents->Describe(agent);
    world.EditTactic(kRush, R"({ "ability": "asset://abilities/test/act.sdata",
                                 "needs": [ { "query": "test.eager", "require": { "min": 2 } } ] })");
    world.Step(30);
    EXPECT_EQ(world.StateOf(agent).Running, world.Idle) << world.Agents->Describe(agent);
}

TEST(DecisionTactics, AnEditThatChangesWhatATacticRunsStopsTheAgentRunningIt)
{
    TacticWorld world;
    world.LetAbilitiesLast();
    const EntityId agent = world.Agent();
    world.StepWithAbilities(30);
    ASSERT_TRUE(IsAbilityLive(world.Entities, agent, world.Act)) << world.Agents->Describe(agent);
    world.EditTactic(kRush, R"({ "ability": "asset://abilities/test/idle.sdata", "commits": true })");
    world.StepWithAbilities(30);
    EXPECT_FALSE(IsAbilityLive(world.Entities, agent, world.Act))
        << "it went on with what \"rush\" no longer runs: " << world.Agents->Describe(agent);
    EXPECT_TRUE(IsAbilityLive(world.Entities, agent, world.Idle)) << world.Agents->Describe(agent);
}

TEST(DecisionTactics, AnEditThatChangesWhatATacticClaimsMovesTheAgentsPlaceToTheNewClaim)
{
    TacticWorld world;
    world.LetAbilitiesLast();
    GameplayTagRegistry& tags = world.Entities.GetResource<GameplayTagRegistry>();
    const GameplayTagId before = tags.FindTag("test.claim.rush");
    const GameplayTagId after = *tags.RegisterTag("test.claim.charge");
    const ClaimBoard& board = world.Entities.GetResource<ClaimBoard>();
    const EntityId agent = SquadAgents(world, 1).front();
    world.StepWithAbilities(30);
    const GameplayTagId squad = tags.FindTag(kSquad);
    ASSERT_TRUE(board.Holds(squad, before, agent)) << world.Agents->Describe(agent);
    world.EditTactic(kRush, R"({ "ability": "asset://abilities/test/act.sdata", "claim": { "tag": "test.claim.charge", "count": 1 } })");
    world.StepWithAbilities(30);
    EXPECT_FALSE(board.Holds(squad, before, agent)) << world.Agents->Describe(agent);
    EXPECT_TRUE(board.Holds(squad, after, agent)) << world.Agents->Describe(agent);

    world.Entities.DestroyEntity(agent);
    EXPECT_EQ(board.Count(squad, after), 0u) << "an agent that ends leaves its place";
}

TEST(DecisionTactics, ATacticEditedAsItsAgentIsGivenAnotherProfileIsNotMistakenForWhatItRan)
{
    TacticWorld world;
    world.LetAbilitiesLast();
    world.OtherProfile = world.Profile;
    world.OtherProfile.Name = "other brute";
    const EntityId agent = world.Agent();
    world.StepWithAbilities(30);
    ASSERT_TRUE(IsAbilityLive(world.Entities, agent, world.Act)) << world.Agents->Describe(agent);
    world.EditTactic(kRush, R"({ "ability": "asset://abilities/test/idle.sdata" })");
    // As another agent's decision would, before this one comes to its own.
    (void)world.Agents->OptionAt(world.Entities, world.Profile, 0);
    world.OnOtherProfile.push_back(agent);
    world.StepWithAbilities(30);
    EXPECT_FALSE(IsAbilityLive(world.Entities, agent, world.Act)) << world.Agents->Describe(agent);
}

TEST(DecisionTactics, WhatAnAgentRunsGoesOnThroughAnEditThatDoesNotChangeIt)
{
    TacticWorld world;
    world.LetAbilitiesLast();
    const EntityId agent = world.Agent();
    world.StepWithAbilities(60);
    ASSERT_TRUE(IsAbilityLive(world.Entities, agent, world.Act)) << world.Agents->Describe(agent);
    world.EditTactic(kRest, R"({ "ability": "asset://abilities/test/act.sdata" })");
    world.EditTactic(kRush, R"({ "label": "Rush", "ability": "asset://abilities/test/act.sdata",
                                 "claim": { "tag": "test.claim.rush", "count": 2 } })");
    (void)world.Entities.GetResource<GameplayTagRegistry>().RegisterTag("test.unrelated");
    world.StepWithAbilities(30);
    EXPECT_GT(world.StateOf(agent).OptionSeconds, 1.0f) << "it began again: " << world.Agents->Describe(agent);
    EXPECT_TRUE(world.Ended.empty());
}

TEST(DecisionTactics, AnAgentWithATacticThatIsNotThereDoesNotDecideAndSaysWhichOnce)
{
    TacticWorld world;
    world.Profile.Tactics.back().Tactic = "asset://data/test/rset.sdata";
    const EntityId agent = world.Agent();
    world.Step(60);
    EXPECT_FALSE(world.StateOf(agent).Running.IsValid()) << world.Agents->Describe(agent);
    EXPECT_EQ(world.Log.Count(LogLevel::Error, "Decision profile 'brute' did not bind: tactic 'rest' ('asset://data/test/rset.sdata'): it did not load"), 1u);
}

TEST(DecisionTactics, AValueTheTacticCannotTakeIsReportedWithBoth)
{
    TacticWorld world;
    world.Profile.Tactics.front().Parameters = { { .Key = "most_eager", .Value = 1.0 } };
    (void)world.Agent();
    world.Step(30);
    EXPECT_EQ(world.Log.Count(LogLevel::Error, "tactic 'rush' ('asset://data/test/rush.sdata'): parameter 'most_eager' is not declared"), 1u);

    (void)world.Entities.GetResource<GameplayTagRegistry>().RegisterTag("test.unrelated");
    world.Step(30);
    EXPECT_EQ(world.Log.Count(LogLevel::Error, "parameter 'most_eager' is not declared"), 2u)
        << "tried again for another reason, it no longer says why";
}

TEST(DecisionTactics, AQueryNothingAnswersIsReportedWithTheTactic)
{
    TacticWorld world(kRushOrRest, R"({ "ability": "asset://abilities/test/act.sdata",
                                        "needs": [ { "query": "test.egaer", "require": { "min": 1 } } ] })");
    (void)world.Agent();
    world.Step(30);
    EXPECT_EQ(world.Log.Count(LogLevel::Error, "'rush'"), 1u);
    EXPECT_EQ(world.Log.Count(LogLevel::Error, "'test.egaer'"), 1u);
}

TEST(DecisionTactics, ATagThatIsNotRegisteredIsReportedAndLeftOut)
{
    TacticWorld world(kRushOrRest, R"({ "ability": "asset://abilities/test/act.sdata", "tags": ["test.atack"] })");
    const EntityId agent = world.Agent();
    world.Step(30);
    EXPECT_EQ(world.StateOf(agent).Running, world.Act) << world.Agents->Describe(agent);
    EXPECT_EQ(world.Log.Count(LogLevel::Error, "'test.atack'"), 1u);
}

TEST(DecisionTactics, NeedsAndPreferencesTogetherAreAsManyAsAnOptionAsks)
{
    const auto needing = [](std::size_t count) {
        std::string needs;
        for (std::size_t index = 0; index < count; ++index)
            needs += std::format(R"({}{{ "query": "test.eager", "require": {{ "min": 0 }} }})", index == 0 ? "" : ",");
        return std::format(R"({{ "ability": "asset://abilities/test/act.sdata", "needs": [ {} ] }})", needs);
    };
    // Beside the one thing the profile prefers.
    TacticWorld full(kRushOrRest, needing(kMaxSelectionConsiderations - 1));
    EXPECT_EQ(full.Agents->OptionAt(full.Entities, full.Profile, 0).Name, "rush");
    full.EditTactic(kRush, needing(kMaxSelectionConsiderations));
    EXPECT_EQ(full.Agents->OptionAt(full.Entities, full.Profile, 0).Name, "");
    EXPECT_EQ(full.Log.Count(LogLevel::Error, "tactic 'rush' asks 33 questions, and 32 is the most"), 1u);
}

TEST(DecisionTactics, AVariantOfAnAgentChangesOneTacticByItsName)
{
    DataFieldSchema schema;
    AuthoredValueTraits<DecisionProfile>::Describe(schema);
    const JsonValue brute = *JsonParse(kRushOrRest);
    const JsonValue change = *JsonParse(R"({ "name": "timid brute", "tactics": {
        "rush": { "parameters": { "least_eager": { "value": 3 } } },
        "rest": { "hold_for": 2 } } })");
    const CompositionLayerInput<JsonValue> base{ &brute, "brute", nullptr };
    CompositionReport report;
    const JsonValue timid = ComposeLayers<JsonValue>(&base, {}, { &change, "timid", nullptr }, { .Schema = &schema }, report);
    ASSERT_TRUE(report.Diagnostics.empty()) << report.Diagnostics.front().Message;

    DecisionProfile profile;
    std::string error;
    ASSERT_TRUE(CheckAndReadAuthoredData(timid, profile, error, "$")) << error;
    ASSERT_EQ(profile.Tactics.size(), 2u);
    EXPECT_EQ(profile.Tactics[0].Tactic, kRush);
    EXPECT_EQ(profile.Tactics[0].Prefers.size(), 1u);
    ASSERT_EQ(profile.Tactics[0].Parameters.size(), 1u);
    EXPECT_EQ(profile.Tactics[0].Parameters.front().Value, 3.0);
    EXPECT_EQ(profile.Tactics[1].HoldFor, 2.0f);
}

TEST(DecisionTactics, AnAgentDecidesOnceItsMissingTacticArrives)
{
    constexpr std::string_view late = "asset://data/test/late.sdata";
    TacticWorld world;
    world.Profile.Tactics.back().Tactic = late;
    const EntityId agent = world.Agent();
    world.Step(30);
    ASSERT_FALSE(world.StateOf(agent).Running.IsValid());
    world.AddDataFile(late, "decision.tactic", kRestTactic);
    world.Step(30);
    EXPECT_EQ(world.StateOf(agent).Running, world.Act) << world.Agents->Describe(agent);
}

TEST(DecisionTactics, ATagRegisteredLaterReachesTheTacticThatNamesIt)
{
    TacticWorld world(kRushOrRest, R"({ "ability": "asset://abilities/test/act.sdata", "tags": ["test.late"] })");
    EXPECT_TRUE(world.Agents->OptionAt(world.Entities, world.Profile, 0).Tags.empty());
    const GameplayTagId late = *world.Entities.GetResource<GameplayTagRegistry>().RegisterTag("test.late");
    const DecisionOption rush = world.Agents->OptionAt(world.Entities, world.Profile, 0);
    ASSERT_EQ(rush.Tags.size(), 1u);
    EXPECT_EQ(rush.Tags.front(), late);
}

TEST(DecisionTactics, AnAgentsValueReachesThePlaceItsTacticGoes)
{
    TacticWorld world(kRushOrRest, R"({
        "parameters": [ { "key": "away", "default": 3 } ],
        "ability": "asset://abilities/test/act.sdata", "position": "asset://data/test/here.sdata",
        "position_parameters": [ { "key": "distance", "value": { "param": "away" } } ] })");
    world.RunPlaces(R"({
        "parameters": [ { "key": "distance", "default": 1 } ],
        "generators": [ { "generator": "candidates.generator.ring",
                          "arguments": { "points_per_ring": 1, "outer_radius": { "param": "distance" }, "project": false } } ],
        "selection": { "mode": "best" } })");
    world.Profile.Tactics.front().Parameters = { { .Key = "away", .Value = 6.0 } };
    const EntityId agent = world.Agent();
    world.Step(30);
    ASSERT_TRUE(world.StateOf(agent).HasDestination) << world.Agents->Describe(agent);
    EXPECT_NEAR(world.StateOf(agent).Destination.Magnitude(), 6.0f, 1e-3f);
}

TEST(DecisionTactics, ATacticsClaimLimitsHowManyOfAGroupUseIt)
{
    TacticWorld world;
    const std::vector<EntityId> agents = SquadAgents(world, 4);
    world.Step(60);
    EXPECT_EQ(Acting(world, agents), 1);
}
