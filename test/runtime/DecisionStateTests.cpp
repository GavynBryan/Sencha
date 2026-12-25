// An agent with states chooses only among the tactics of the one it is in, and leaves it by the first of its exits
// that can be taken.

#include "DecisionAgentWorld.h"

#include <core/composition/JsonComposition.h>
#include <logic/Claims.h>
#include <logic/decision/DecisionState.h>

#include <gtest/gtest.h>

#include <array>
#include <format>
#include <string>
#include <string_view>
#include <vector>

namespace
{
    constexpr std::string_view kRest = "asset://data/test/rest.sdata";
    constexpr std::string_view kRush = "asset://data/test/rush.sdata";
    constexpr std::string_view kReel = "asset://data/test/reel.sdata";
    constexpr std::string_view kGoThere = "asset://data/test/go_there.sdata";

    std::string Listed(std::string_view name, std::string_view path)
    {
        return std::format(R"({{ "name": "{}", "tactic": "{}" }})", name, path);
    }

    // "calm" rests; "angry" rushes while eager, so nothing can run there otherwise.
    std::string CalmAndAngry(std::string_view calmExits, std::string_view angryExits = "", std::string_view more = "",
                             std::string_view calmMore = "")
    {
        return std::format(R"({{ "name": "brute", "hostile": "test.hostile", {}
            "states": [
                {{ "name": "calm", {} "tactics": [ {} ], "exits": [ {} ] }},
                {{ "name": "angry", "tactics": [ {} ], "exits": [ {} ] }} ] }})",
                           more, calmMore, Listed("rest", kRest), calmExits, Listed("rush", kRush), angryExits);
    }

    constexpr std::string_view kWhenNear = R"({ "to": "angry", "when": [ { "query": "test.near", "require": { "min": 1 } } ] })";
    constexpr std::string_view kWhenFar = R"({ "to": "calm", "when": [ { "query": "test.near", "require": { "max": 0 } } ] })";

    struct StateWorld : DecisionAgentWorld
    {
        explicit StateWorld(std::string_view profile)
        {
            (void)Entities.GetResource<GameplayTagRegistry>().RegisterTag("test.claim.rush");
            Entities.AddResource<ClaimBoard>();
            AddDataFile(kRest, "decision.tactic", R"({ "ability": "asset://abilities/test/idle.sdata" })");
            AddDataFile(kRush, "decision.tactic", R"({ "ability": "asset://abilities/test/act.sdata",
                "claim": { "tag": "test.claim.rush", "count": 1 },
                "needs": [ { "query": "test.eager", "require": { "min": 1 } } ] })");
            AddDataFile(kReel, "decision.tactic", R"({ "ability": "asset://abilities/test/act.sdata", "commits": true })");
            AddDataFile(kGoThere, "decision.tactic", R"({ "ability": "asset://abilities/test/act.sdata",
                "position": "asset://data/test/here.sdata", "replace_on_arrival": true })");
            LetAbilitiesLast();
            const std::string error = ReadProfile(profile, Profile);
            EXPECT_EQ(error, "");
        }

        // Ends the ability the agent runs, as a phase that is over does, without a decision.
        void EndAbility(EntityId agent)
        {
            Entities.GetResource<AbilityRequestQueue>().Push(
                { .Kind = AbilityRequestKind::Cancel, .Actor = agent, .Ability = StateOf(agent).Running, .Instigator = agent });
            RunAbilityPass(Entities, AbilityHost{}, FixedSimTime{ .TickIndex = Tick });
        }

        [[nodiscard]] bool Says(EntityId agent, std::string_view text) const
        {
            return Agents->Describe(agent).find(text) != std::string::npos;
        }

        [[nodiscard]] std::string_view StateNameOf(EntityId agent) const
        {
            const std::uint32_t state = StateOf(agent).State;
            return state < Profile.States.size() ? std::string_view(Profile.States[state].Name) : "none";
        }
    };

    void ExpectRefused(std::string_view json, std::string_view why)
    {
        DecisionProfile profile;
        const std::string error = ReadProfile(json, profile);
        EXPECT_NE(error.find(why), std::string::npos) << error;
    }
}

TEST(DecisionStates, AProfileThatDoesNotFitSaysWhy)
{
    ExpectRefused(CalmAndAngry(R"({ "to": "angr", "on": "nothing_possible" })"), "the exit from 'calm' to 'angr' leads to no state it has");
    ExpectRefused(CalmAndAngry(kWhenNear, "", R"("from_any_state": [ { "to": "fled", "on": "nothing_possible" } ],)"),
                  "the exit from any state to 'fled' leads to no state it has");
    ExpectRefused(CalmAndAngry(kWhenNear, "", R"("start": "asleep",)"), "it starts in 'asleep'");
    ExpectRefused(CalmAndAngry(R"({ "to": "calm", "on": "done" })"), "state 'calm' has an exit to itself");
    ExpectRefused(CalmAndAngry(R"({ "to": "angry" })"), "it would always be taken");
    ExpectRefused(CalmAndAngry(R"({ "to": "angry", "on": "done", "tactic": "nap" })"), "tactic 'nap' is done, which it does not list");
    ExpectRefused(CalmAndAngry(R"({ "to": "angry", "on": "nothing_possible", "tactic": "rest" })"), "which only an exit on 'done' does");
    ExpectRefused(CalmAndAngry(kWhenNear, "", R"("from_any_state": [ { "to": "calm", "on": "done", "tactic": "nap" } ],)"),
                  "names a tactic no state lists");
    ExpectRefused(CalmAndAngry(R"({ "to": "angry", "when": [ { "query": "test.near", "score": { "weight": 1,
                                    "curve": { "shape": "linear", "low": 0, "high": 1 } } } ] })"),
                  "an exit's condition passes or fails");
    ExpectRefused(CalmAndAngry(kWhenNear, "", R"("switch_margin": 0.2,)"), "each state has one");
    ExpectRefused(CalmAndAngry(kWhenNear, "", "", R"("choose": "first", "switch_margin": 0.2,)"),
                  "which only 'choose': 'best' uses");
    ExpectRefused(CalmAndAngry(kWhenNear, "", "", R"("choose": "near_best", "band_width": 0.1, "switch_margin": 0.2,)"),
                  "which only 'choose': 'best' uses");
    ExpectRefused(CalmAndAngry(kWhenNear, "", "", R"("choose": "near_best",)"), "a 'band_width' above 0");
    ExpectRefused(CalmAndAngry(kWhenNear, "", "", R"("band_width": 0.1,)"), "needs both 'choose': 'near_best'");
    ExpectRefused(CalmAndAngry(kWhenNear, "", R"("tactics": [ { "name": "rest", "tactic": "asset://data/test/rest.sdata" } ],)"),
                  "it chooses from 'states' or from 'tactics', one of the two");
    ExpectRefused(R"({ "name": "brute", "hostile": "test.hostile", "start": "calm",
                       "tactics": [ { "name": "rest", "tactic": "asset://data/test/rest.sdata" } ] })",
                  "are for a profile with states");
}

TEST(DecisionStates, AProfileHoldsSixteenStatesAndSixteenExitsFromEachAndFromAny)
{
    const auto repeated = [](int count, auto&& write) {
        std::string text;
        for (int index = 0; index < count; ++index)
            text += (index == 0 ? "" : ", ") + write(index);
        return text;
    };
    const auto exits = [&](int count) { return repeated(count, [](int) { return std::string(kWhenNear); }); };
    const auto states = [&](int count) {
        return std::format(R"({{ "name": "brute", "hostile": "test.hostile", "states": [ {} ] }})", repeated(count, [](int index) {
            return std::format(R"({{ "name": "s{}", "tactics": [ {} ] }})", index, Listed("rest", kRest));
        }));
    };
    const auto fromAny = [&](int count) { return std::format(R"("from_any_state": [ {} ],)", exits(count)); };
    DecisionProfile profile;
    EXPECT_EQ(ReadProfile(states(16), profile), "");
    EXPECT_EQ(ReadProfile(CalmAndAngry(exits(16), "", fromAny(16)), profile), "");
    ExpectRefused(states(17), "it has 17 states, and 16 is the most");
    ExpectRefused(CalmAndAngry(exits(17)), "state 'calm' has 17 exits, and 16 is the most");
    ExpectRefused(CalmAndAngry(kWhenNear, "", fromAny(17)), "it has 17 exits from any state, and 16 is the most");
}

TEST(DecisionStates, AnAgentChoosesOnlyInItsStateAndLeavesItByAnExitWhoseConditionHolds)
{
    StateWorld world(CalmAndAngry(kWhenNear, kWhenFar));
    const EntityId agent = world.Agent();
    EXPECT_FALSE(world.Decisions.StateSeconds(agent)) << "it has not decided yet";
    world.StepWithAbilities(60);
    EXPECT_EQ(world.StateNameOf(agent), "calm") << world.Agents->Describe(agent);
    EXPECT_EQ(world.StateOf(agent).Running, world.Idle) << "what it could do in the other state was considered";

    world.Mood.Near = 1.0f;
    world.StepWithAbilities(16);
    EXPECT_EQ(world.StateNameOf(agent), "angry") << world.Agents->Describe(agent);
    EXPECT_EQ(world.StateOf(agent).Running, world.Act) << "the new state chooses at once: " << world.Agents->Describe(agent);
    EXPECT_LT(world.Decisions.StateSeconds(agent).value_or(1.0f), 0.3f);

    world.Mood.Near = 0.0f;
    world.StepWithAbilities(16);
    EXPECT_EQ(world.StateNameOf(agent), "calm") << world.Agents->Describe(agent);
    EXPECT_TRUE(world.Log.Warnings().empty()) << world.Log.Warnings().front();
    EXPECT_TRUE(world.Log.Errors().empty()) << world.Log.Errors().front();
}

TEST(DecisionStates, ItStartsInTheStateItsProfileNames)
{
    StateWorld world(CalmAndAngry(kWhenNear, kWhenFar, R"("start": "angry",)"));
    world.Mood.Near = 0.5f;
    const EntityId agent = world.Agent();
    world.StepWithAbilities(30);
    EXPECT_EQ(world.StateNameOf(agent), "angry") << world.Agents->Describe(agent);
}

TEST(DecisionStates, OfExitsThatHoldTogetherOneFromAnyStateIsTakenAndThenTheEarlier)
{
    // From "calm", near 1 opens its own two exits; near 2 opens the one from any state as well.
    const std::string together = std::format(R"({{ "name": "brute", "hostile": "test.hostile",
        "from_any_state": [ {{ "to": "fled", "when": [ {{ "query": "test.near", "require": {{ "min": 2 }} }} ] }} ],
        "states": [
            {{ "name": "calm", "tactics": [ {0} ], "exits": [ {1}, {{ "to": "wary", "when": [ {{ "query": "test.near", "require": {{ "min": 1 }} }} ] }} ] }},
            {{ "name": "angry", "tactics": [ {0} ] }}, {{ "name": "wary", "tactics": [ {0} ] }}, {{ "name": "fled", "tactics": [ {0} ] }} ] }})",
                                             Listed("rest", kRest), kWhenNear);
    for (const auto& [near, state] : { std::pair{ 1.0f, "angry" }, std::pair{ 2.0f, "fled" } })
    {
        StateWorld world(together);
        world.Mood.Near = near;
        const EntityId agent = world.Agent();
        world.StepWithAbilities(16);
        EXPECT_EQ(world.StateNameOf(agent), state) << world.Agents->Describe(agent);
    }
}

TEST(DecisionStates, AnExitFromAnyStateIsNotTakenFromTheStateItLeadsTo)
{
    const std::string profile = std::format(R"({{ "name": "brute", "hostile": "test.hostile",
        "from_any_state": [ {{ "to": "fled", "when": [ {{ "query": "test.near", "require": {{ "min": 2 }} }} ] }} ],
        "states": [
            {{ "name": "calm", "tactics": [ {0} ], "exits": [ {1}, {{ "to": "fled", "on": "nothing_possible" }} ] }},
            {{ "name": "angry", "tactics": [ {0} ], "exits": [ {2} ] }},
            {{ "name": "fled", "tactics": [ {0} ], "exits": [ {2} ] }} ] }})", Listed("rest", kRest), kWhenNear, kWhenFar);
    StateWorld world(profile);
    const EntityId agent = world.Agent();
    world.StepWithAbilities(20);
    world.Mood.Near = 1.0f;
    world.StepWithAbilities(16);
    EXPECT_EQ(world.StateNameOf(agent), "angry") << world.Agents->Describe(agent);
    world.Mood.Near = 2.0f;
    world.StepWithAbilities(16);
    EXPECT_EQ(world.StateNameOf(agent), "fled") << world.Agents->Describe(agent);
    world.StepWithAbilities(60);
    EXPECT_GT(world.StateOf(agent).StateSeconds, 0.9f) << "an exit to the state it is in started that state again";
}

TEST(DecisionStates, AStateWhereNothingCouldRunIsNotEntered)
{
    StateWorld world(CalmAndAngry(kWhenNear, kWhenFar));
    world.Mood = { .Eager = 0.0f, .Near = 1.0f };
    const EntityId agent = world.Agent();
    world.StepWithAbilities(60);
    EXPECT_EQ(world.StateNameOf(agent), "calm") << world.Agents->Describe(agent);
    EXPECT_TRUE(world.Says(agent, "exit from calm to angry: nothing there could run")) << world.Agents->Describe(agent);
    EXPECT_GT(world.StateOf(agent).StateSeconds, 0.5f) << "looking at another state lost its time in this one";
}

TEST(DecisionStates, AStateWithNoTacticsIsEnteredAndIsOneToStandIdleIn)
{
    StateWorld world(std::format(R"({{ "name": "brute", "hostile": "test.hostile", "states": [
        {{ "name": "asleep", "tactics": [], "exits": [ {} ] }},
        {{ "name": "angry", "tactics": [ {} ], "exits": [
            {{ "to": "asleep", "when": [ {{ "query": "test.near", "require": {{ "max": 0 }} }} ] }} ] }} ] }})",
                                 kWhenNear, Listed("rush", kRush)));
    const EntityId agent = world.Agent();
    world.StepWithAbilities(60);
    EXPECT_EQ(world.StateNameOf(agent), "asleep");
    EXPECT_FALSE(world.StateOf(agent).Running.IsValid());

    world.Mood.Near = 1.0f;
    world.StepWithAbilities(16);
    EXPECT_EQ(world.StateOf(agent).Running, world.Act) << world.Agents->Describe(agent);
    world.Mood.Near = 0.0f;
    world.StepWithAbilities(16);
    EXPECT_EQ(world.StateNameOf(agent), "asleep") << world.Agents->Describe(agent);
    EXPECT_FALSE(world.StateOf(agent).Running.IsValid()) << "it stopped";
    EXPECT_TRUE(world.Log.Warnings().empty()) << world.Log.Warnings().front();
}

TEST(DecisionStates, AStateWhoseOnlyTacticOthersHaveClaimedIsNotEntered)
{
    StateWorld world(CalmAndAngry(kWhenNear, kWhenFar));
    world.Mood.Near = 1.0f;
    const std::vector<EntityId> agents = SquadAgents(world, 3);
    world.StepWithAbilities(60);
    EXPECT_EQ(std::ranges::count_if(agents, [&](EntityId agent) { return world.StateNameOf(agent) == "angry"; }), 1);
    EXPECT_EQ(std::ranges::count_if(agents, [&](EntityId agent) { return world.StateOf(agent).Running == world.Idle; }), 2);
}

TEST(DecisionStates, AStateIsStayedInUnlessTheExitInterrupts)
{
    constexpr std::string_view stay = R"("stay_at_least": 1,)";
    StateWorld patient(CalmAndAngry(kWhenNear, kWhenFar, "", stay));
    patient.Mood.Near = 1.0f;
    const EntityId waits = patient.Agent();
    patient.StepWithAbilities(45);
    EXPECT_EQ(patient.StateNameOf(waits), "calm") << patient.Agents->Describe(waits);
    EXPECT_TRUE(patient.Says(waits, "may not leave yet")) << patient.Agents->Describe(waits);
    patient.StepWithAbilities(45);
    EXPECT_EQ(patient.StateNameOf(waits), "angry") << patient.Agents->Describe(waits);

    const std::string both = std::format(R"({}, {{ "to": "angry", "interrupts": true, "when": [ {{ "query": "test.near", "require": {{ "min": 1 }} }} ] }})", kWhenNear);
    StateWorld startled(CalmAndAngry(both, kWhenFar, "", stay));
    startled.Mood.Near = 1.0f;
    const EntityId leaves = startled.Agent();
    startled.StepWithAbilities(30);
    EXPECT_EQ(startled.StateNameOf(leaves), "angry") << "an exit that may not interrupt hid one that may: "
                                                    << startled.Agents->Describe(leaves);
}

TEST(DecisionStates, TimeInAStateRunsOnWhileTheGameHoldsTheAgent)
{
    StateWorld world(CalmAndAngry(kWhenNear, kWhenFar, "", R"("stay_at_least": 1,)"));
    const EntityId agent = world.Agent();
    world.StepWithAbilities(15);
    world.HoldEveryone = true;
    world.StepWithAbilities(60);
    world.HoldEveryone = false;
    world.Mood.Near = 1.0f;
    world.StepWithAbilities(1);
    EXPECT_EQ(world.StateNameOf(agent), "angry") << world.Agents->Describe(agent);
}

namespace
{
    // "caught" reels, which commits; "calm" rests.
    std::string CaughtAndCalm(std::string_view exit)
    {
        return std::format(R"({{ "name": "brute", "hostile": "test.hostile", "states": [
            {{ "name": "caught", "tactics": [ {} ], "exits": [ {} ] }}, {{ "name": "calm", "tactics": [ {} ] }} ] }})",
                           Listed("reel", kReel), exit, Listed("rest", kRest));
    }
}

TEST(DecisionStates, AStateMayDrawAmongTheTacticsThatScoreNearTheBest)
{
    constexpr std::string_view pace = "asset://data/test/pace.sdata";
    const auto scoring = [](std::string_view name, std::string_view tactic, float score) {
        return std::format(R"({{ "name": "{}", "tactic": "{}", "prefers": [ {{ "query": "test.near", "score": {{
            "curve": {{ "shape": "linear", "low": 0, "high": {} }} }} }} ] }})", name, tactic, 1.0f / score);
    };
    StateWorld world(std::format(R"({{ "name": "brute", "hostile": "test.hostile", "decision_seconds": 0, "states": [
        {{ "name": "calm", "choose": "near_best", "band_width": 0.1, "tactics": [ {}, {}, {} ] }} ] }})",
                                 scoring("best", kRest, 0.9f), scoring("near", pace, 0.85f), scoring("far", kRest, 0.5f)));
    world.AddDataFile(pace, "decision.tactic", R"({ "ability": "asset://abilities/test/act.sdata" })");
    world.Mood.Near = 1.0f;
    const EntityId agent = world.Agent();
    std::array<int, 3> drawn{};
    for (int tick = 0; tick < 60; ++tick)
    {
        world.Step();
        ++drawn.at(world.StateOf(agent).Option);
    }
    EXPECT_GT(drawn[0], 0) << world.Agents->Describe(agent);
    EXPECT_GT(drawn[1], 0) << world.Agents->Describe(agent);
    EXPECT_EQ(drawn[2], 0) << world.Agents->Describe(agent);
}

TEST(DecisionStates, AnAbilityThatCommitsIsLeftOnlyByAnExitThatInterrupts)
{
    StateWorld held(CaughtAndCalm(R"({ "to": "calm", "when": [ { "query": "test.near", "require": { "min": 1 } } ] })"));
    const EntityId waits = held.Agent();
    held.StepWithAbilities(20);
    held.Mood.Near = 1.0f;
    held.StepWithAbilities(60);
    EXPECT_EQ(held.StateNameOf(waits), "caught") << held.Agents->Describe(waits);
    EXPECT_EQ(held.StateOf(waits).Running, held.Act);
    held.EndAbility(waits);
    held.StepWithAbilities(1);
    EXPECT_EQ(held.StateNameOf(waits), "calm") << held.Agents->Describe(waits);

    StateWorld cut(CaughtAndCalm(R"({ "to": "calm", "interrupts": true, "when": [ { "query": "test.near", "require": { "min": 1 } } ] })"));
    const EntityId leaves = cut.Agent();
    cut.StepWithAbilities(60);
    EXPECT_EQ(cut.StateOf(leaves).Running, cut.Act) << "it holds: " << cut.Agents->Describe(leaves);
    EXPECT_TRUE(cut.Says(leaves, "holding reel, which commits")) << cut.Agents->Describe(leaves);
    cut.Mood.Near = 1.0f;
    cut.StepWithAbilities(16);
    EXPECT_EQ(cut.StateNameOf(leaves), "calm") << cut.Agents->Describe(leaves);
    EXPECT_EQ(cut.StateOf(leaves).Running, cut.Idle);
}

TEST(DecisionStates, AfterAnAbilityThatCommitsItChoosesAtOnceThoughAnExitCouldHaveInterrupted)
{
    StateWorld world(std::format(R"({{ "name": "brute", "hostile": "test.hostile", "decision_seconds": 2, "states": [
        {{ "name": "caught", "choose": "first", "tactics": [ {}, {} ],
           "exits": [ {{ "to": "calm", "interrupts": true, "when": [ {{ "query": "test.near", "require": {{ "min": 1 }} }} ] }} ] }},
        {{ "name": "calm", "tactics": [ {} ] }} ] }})", Listed("reel", kReel), Listed("rest", kRest), Listed("rest", kRest)));
    const EntityId agent = world.Agent();
    world.StepWithAbilities(150);
    ASSERT_EQ(world.StateOf(agent).Running, world.Act) << world.Agents->Describe(agent);
    ASSERT_GT(world.StateOf(agent).OptionSeconds, 0.1f);
    world.EndAbility(agent);
    world.StepWithAbilities(1);
    EXPECT_TRUE(IsAbilityLive(world.Entities, agent, world.Act)) << "it stood idle until its clock said to decide";
}

TEST(DecisionStates, AnExitOnDoneIsTakenTheTickAfterItsTacticsAbilityEnds)
{
    StateWorld world(CalmAndAngry(R"({ "to": "angry", "on": "done", "tactic": "rest" })", kWhenFar, R"("decision_seconds": 2,)",
                                  R"("stay_at_least": 30,)"));
    world.Mood.Near = 1.0f;
    const EntityId agent = world.Agent();
    world.StepWithAbilities(150);
    EXPECT_EQ(world.StateNameOf(agent), "calm") << world.Agents->Describe(agent);
    world.EndAbility(agent);
    world.StepWithAbilities(1);
    EXPECT_EQ(world.StateNameOf(agent), "angry") << "it waited for its clock, or for the state's: " << world.Agents->Describe(agent);
    EXPECT_EQ(world.Ended, std::vector<std::string>{ "rest" });
}

TEST(DecisionStates, AnExitOnDoneOfOneTacticIsNotTakenForAnother)
{
    const std::string profile = std::format(R"({{ "name": "brute", "hostile": "test.hostile", "states": [
        {{ "name": "calm", "choose": "first", "tactics": [ {}, {} ], "exits": [ {{ "to": "angry", "on": "done", "tactic": "rush" }} ] }},
        {{ "name": "angry", "tactics": [ {} ] }} ] }})", Listed("rush", kRush), Listed("rest", kRest), Listed("rest", kRest));
    StateWorld world(profile);
    world.Mood.Eager = 0.0f;
    const EntityId agent = world.Agent();
    world.StepWithAbilities(20);
    world.EndAbility(agent);
    world.StepWithAbilities(2);
    EXPECT_EQ(world.StateNameOf(agent), "calm") << world.Agents->Describe(agent);
    world.Mood.Eager = 1.0f;
    world.StepWithAbilities(20);
    EXPECT_EQ(world.StateOf(agent).Running, world.Act) << "the first that can run: " << world.Agents->Describe(agent);
    world.EndAbility(agent);
    world.StepWithAbilities(1);
    EXPECT_EQ(world.StateNameOf(agent), "angry") << world.Agents->Describe(agent);
}

TEST(DecisionStates, WithNothingToDoItTakesTheExitForThatOrStops)
{
    constexpr std::string_view startAngry = R"("start": "angry",)";
    StateWorld leaves(CalmAndAngry(kWhenNear, R"({ "to": "calm", "on": "nothing_possible" })", startAngry));
    const EntityId agent = leaves.Agent();
    leaves.StepWithAbilities(20);
    ASSERT_EQ(leaves.StateNameOf(agent), "angry") << leaves.Agents->Describe(agent);
    leaves.Mood.Eager = 0.0f;
    leaves.StepWithAbilities(16);
    EXPECT_EQ(leaves.StateNameOf(agent), "calm") << leaves.Agents->Describe(agent);
    EXPECT_EQ(leaves.StateOf(agent).Running, leaves.Idle);

    StateWorld stops(CalmAndAngry(kWhenNear, kWhenFar, startAngry));
    stops.Mood = { .Eager = 0.0f, .Near = 1.0f };
    const EntityId stopped = stops.Agent();
    stops.StepWithAbilities(30);
    EXPECT_EQ(stops.StateNameOf(stopped), "angry") << stops.Agents->Describe(stopped);
    EXPECT_FALSE(stops.StateOf(stopped).Running.IsValid());
}

TEST(DecisionStates, ATacticWithNowhereToGoLeavesNothingPossible)
{
    constexpr std::string_view nowhere = R"({
        "generators": [{ "generator": "candidates.generator.points", "arguments": { "slot": "target" } }],
        "slots": [ { "name": "target", "query": "decision.known_position", "required": false } ], "selection": { "mode": "best" } })";
    const std::string profile = std::format(R"({{ "name": "brute", "hostile": "test.hostile", "states": [
        {{ "name": "angry", "tactics": [ {} ], "exits": [ {{ "to": "calm", "on": "nothing_possible" }} ] }},
        {{ "name": "calm", "tactics": [ {} ] }} ] }})", Listed("go", kGoThere), Listed("rest", kRest));
    StateWorld world(profile);
    world.RunPlaces(nowhere);
    const EntityId agent = world.Agent();
    world.StepWithAbilities(20);
    EXPECT_EQ(world.StateNameOf(agent), "calm") << world.Agents->Describe(agent);
}

TEST(DecisionStates, AStateWhoseTacticJustFoundNowhereToGoIsNotEnteredAgainUntilThatIsForgotten)
{
    constexpr std::string_view nowhere = R"({
        "generators": [{ "generator": "candidates.generator.points", "arguments": { "slot": "target" } }],
        "slots": [ { "name": "target", "query": "decision.known_position", "required": false } ], "selection": { "mode": "best" } })";
    const std::string profile = std::format(R"({{ "name": "brute", "hostile": "test.hostile", "unavailable_seconds": 2, "states": [
        {{ "name": "calm", "tactics": [ {} ], "exits": [ {} ] }},
        {{ "name": "angry", "tactics": [ {} ], "exits": [ {{ "to": "calm", "on": "nothing_possible" }} ] }} ] }})",
                                            Listed("rest", kRest), kWhenNear, Listed("go", kGoThere));
    StateWorld world(profile);
    world.RunPlaces(nowhere);
    world.Mood.Near = 1.0f;
    const EntityId agent = world.Agent();
    world.StepWithAbilities(60);
    EXPECT_EQ(world.StateNameOf(agent), "calm") << world.Agents->Describe(agent);
    EXPECT_TRUE(world.Says(agent, "nothing there could run")) << world.Agents->Describe(agent);
    EXPECT_GT(world.StateOf(agent).StateSeconds, 0.5f) << "it went back and forth";
}

TEST(DecisionStates, WithNothingToDoItStillStaysUnlessTheExitInterrupts)
{
    const auto profile = [](std::string_view interrupts) {
        return std::format(R"({{ "name": "brute", "hostile": "test.hostile", "states": [
            {{ "name": "angry", "stay_at_least": 2, "tactics": [ {} ], "exits": [ {{ "to": "calm", "on": "nothing_possible"{} }} ] }},
            {{ "name": "calm", "tactics": [ {} ] }} ] }})", Listed("rush", kRush), interrupts, Listed("rest", kRest));
    };
    for (const auto& [interrupts, state] : { std::pair{ "", "angry" }, std::pair{ R"(, "interrupts": true)", "calm" } })
    {
        StateWorld world(profile(interrupts));
        world.Mood.Eager = 0.0f;
        const EntityId agent = world.Agent();
        world.StepWithAbilities(60);
        EXPECT_EQ(world.StateNameOf(agent), state) << world.Agents->Describe(agent);
    }
}

TEST(DecisionStates, ATacticThatCommitsIsSomethingToDoWhateverItNeeds)
{
    constexpr std::string_view seize = "asset://data/test/seize.sdata";
    StateWorld world(std::format(R"({{ "name": "brute", "hostile": "test.hostile", "states": [
        {{ "name": "angry", "tactics": [ {} ], "exits": [ {{ "to": "calm", "on": "nothing_possible", "interrupts": true }} ] }},
        {{ "name": "calm", "tactics": [ {} ] }} ] }})", Listed("seize", seize), Listed("rest", kRest)));
    world.AddDataFile(seize, "decision.tactic", R"({ "ability": "asset://abilities/test/act.sdata", "commits": true,
        "needs": [ { "query": "test.eager", "require": { "min": 1 } } ] })");
    const EntityId agent = world.Agent();
    world.StepWithAbilities(20);
    world.Mood.Eager = 0.0f;
    world.StepWithAbilities(60);
    EXPECT_EQ(world.StateNameOf(agent), "angry") << world.Agents->Describe(agent);
    EXPECT_EQ(world.StateOf(agent).Running, world.Act);
}

TEST(DecisionStates, ExitsThatLeadRoundInARingAreTakenOneADecision)
{
    const auto always = [](std::string_view to) {
        return std::format(R"({{ "to": "{}", "when": [ {{ "query": "test.near", "require": {{ "min": 0 }} }} ] }})", to);
    };
    StateWorld world(CalmAndAngry(always("angry"), always("calm"), R"("decision_seconds": 0,)"));
    const EntityId agent = world.Agent();
    std::string visited;
    for (int tick = 0; tick < 6; ++tick)
    {
        world.StepWithAbilities(1);
        visited += world.StateNameOf(agent).front();
    }
    EXPECT_EQ(visited, "acacac");
}

TEST(DecisionStates, TheSameTacticCarriesOnIntoTheNextState)
{
    const std::string profile = std::format(R"({{ "name": "brute", "hostile": "test.hostile", "states": [
        {{ "name": "calm", "tactics": [ {{ "name": "wait", "tactic": "{0}", "hold_for": 9 }} ], "exits": [ {1} ] }},
        {{ "name": "angry", "choose": "first", "tactics": [ {2}, {3} ] }} ] }})", kRest, kWhenNear, Listed("rush", kRush),
                                            Listed("rest", kRest));
    StateWorld same(profile);
    same.Mood.Eager = 0.0f;
    const EntityId agent = same.Agent();
    same.StepWithAbilities(60);
    same.Mood.Near = 1.0f;
    same.StepWithAbilities(16);
    ASSERT_EQ(same.StateNameOf(agent), "angry") << same.Agents->Describe(agent);
    EXPECT_GT(same.StateOf(agent).OptionSeconds, 1.0f) << "it began again: " << same.Agents->Describe(agent);
    EXPECT_TRUE(same.Ended.empty());
    EXPECT_TRUE(IsAbilityLive(same.Entities, agent, same.Idle));

    StateWorld other(profile);
    other.Mood.Near = 1.0f;
    const EntityId rushes = other.Agent();
    other.StepWithAbilities(40);
    EXPECT_EQ(other.StateOf(rushes).Running, other.Act) << "a tactic's hold outlasted its state: " << other.Agents->Describe(rushes);
}

TEST(DecisionStates, ATacticThatCarriesOnKeepsItsClaimAndItsPlace)
{
    constexpr std::string_view hold = "asset://data/test/hold.sdata";
    StateWorld world(std::format(R"({{ "name": "brute", "hostile": "test.hostile", "states": [
        {{ "name": "calm", "tactics": [ {0} ], "exits": [ {1} ] }}, {{ "name": "angry", "tactics": [ {0} ] }} ] }})",
                                 Listed("hold", hold), kWhenNear));
    world.AddDataFile(hold, "decision.tactic", R"({ "ability": "asset://abilities/test/act.sdata",
        "position": "asset://data/test/here.sdata", "claim": { "tag": "test.claim.rush", "count": 1 } })");
    world.RunPlaces(kWhereItStands);
    const EntityId agent = SquadAgents(world, 1).front();
    world.StepWithAbilities(20);
    const GameplayTagRegistry& tags = world.Entities.GetResource<GameplayTagRegistry>();
    const auto isClaimed = [&] {
        return world.Entities.GetResource<ClaimBoard>().Holds(tags.FindTag(kSquad),
                                                              tags.FindTag("test.claim.rush"), agent);
    };
    ASSERT_TRUE(isClaimed()) << world.Agents->Describe(agent);
    world.Mood.Near = 1.0f;
    world.StepWithAbilities(16);
    ASSERT_EQ(world.StateNameOf(agent), "angry") << world.Agents->Describe(agent);
    EXPECT_TRUE(isClaimed());
    EXPECT_EQ(world.StateOf(agent).PlaceOption, 1u);
    EXPECT_GT(world.StateOf(agent).DestinationSeconds, 0.2f) << "it chose its place again";
    EXPECT_TRUE(world.Says(agent, "holding hold")) << world.Agents->Describe(agent);
}

TEST(DecisionStates, ATacticThatWaitsInLineForAPlaceKeepsItsTurnInTheNextState)
{
    StateWorld world(std::format(R"({{ "name": "brute", "hostile": "test.hostile", "states": [
        {{ "name": "calm", "tactics": [ {0} ], "exits": [ {1} ] }}, {{ "name": "angry", "tactics": [ {0} ] }} ] }})",
                                 Listed("go", kGoThere), kWhenNear));
    world.RunPlaces(kWhereItStands);
    world.PlaceRuns = 0;
    const EntityId agent = world.Agent();
    world.StepWithAbilities(20);
    world.Mood.Near = 1.0f;
    world.StepWithAbilities(16);
    ASSERT_EQ(world.StateNameOf(agent), "angry") << world.Agents->Describe(agent);
    EXPECT_EQ(world.Agents->Stats().Waiting, 1u);
    EXPECT_EQ(world.Agents->Stats().PlaceWaits, 1u) << "it left the line and joined it again at the back";
}

TEST(DecisionStates, WhatAStatesTacticsAskOfItsTimeIsAnsweredAsItWillBeThere)
{
    constexpr std::string_view brief = "asset://data/test/brief.sdata";
    const std::string profile = std::format(R"({{ "name": "brute", "hostile": "test.hostile", "states": [
        {{ "name": "calm", "tactics": [ {} ],
           "exits": [ {{ "to": "angry", "when": [ {{ "query": "decision.state_seconds", "require": {{ "min": 1 }} }} ] }} ] }},
        {{ "name": "angry", "tactics": [ {} ], "exits": [ {{ "to": "calm", "on": "nothing_possible" }} ] }} ] }})",
                                            Listed("rest", kRest), Listed("brief", brief));
    StateWorld world(profile);
    world.AddDataFile(brief, "decision.tactic", R"({ "ability": "asset://abilities/test/act.sdata",
        "needs": [ { "query": "decision.state_seconds", "require": { "max": 0.6 } } ] })");
    const EntityId agent = world.Agent();
    world.StepWithAbilities(85);
    EXPECT_EQ(world.StateNameOf(agent), "angry") << world.Agents->Describe(agent);
    world.StepWithAbilities(60);
    EXPECT_EQ(world.StateNameOf(agent), "calm") << world.Agents->Describe(agent);
}

TEST(DecisionStates, AnExitTakesAnAgentOutOfTheLineForAPlace)
{
    const std::string profile = std::format(R"({{ "name": "brute", "hostile": "test.hostile", "states": [
        {{ "name": "angry", "tactics": [ {} ], "exits": [ {} ] }}, {{ "name": "calm", "tactics": [ {} ] }} ] }})",
                                            Listed("go", kGoThere),
                                            R"({ "to": "calm", "when": [ { "query": "test.near", "require": { "min": 1 } } ] })",
                                            Listed("rest", kRest));
    StateWorld world(profile);
    world.RunPlaces(kWhereItStands);
    world.PlaceRuns = 0;
    const EntityId agent = world.Agent();
    world.StepWithAbilities(20);
    ASSERT_EQ(world.Agents->Stats().Waiting, 1u) << world.Agents->Describe(agent);
    world.Mood.Near = 1.0f;
    world.StepWithAbilities(16);
    EXPECT_EQ(world.StateOf(agent).Running, world.Idle) << world.Agents->Describe(agent);
    EXPECT_EQ(world.Agents->Stats().Waiting, 0u);
}

TEST(DecisionStates, TheRecordSaysWhatTookItToItsStateAndWhatKeepsItThere)
{
    StateWorld world(CalmAndAngry(kWhenNear, kWhenFar));
    const EntityId agent = world.Agent();
    world.StepWithAbilities(20);
    EXPECT_TRUE(world.Says(agent, "in state 'calm': it starts there")) << world.Agents->Describe(agent);
    EXPECT_TRUE(world.Says(agent, "exit from calm to angry: disqualified by test.near = 0.000")) << world.Agents->Describe(agent);
    EXPECT_FALSE(world.Says(agent, "angry/rush")) << "a tactic of a state it is not in: " << world.Agents->Describe(agent);
    world.Mood.Near = 1.0f;
    world.StepWithAbilities(16);
    EXPECT_TRUE(world.Says(agent, "in state 'angry': from 'calm': test.near = 1.000")) << world.Agents->Describe(agent);
    EXPECT_TRUE(world.Says(agent, "angry/rush: score")) << world.Agents->Describe(agent);
}

TEST(DecisionStates, StatesThatCannotWorkAreReportedByNameOnce)
{
    const std::string profile = CalmAndAngry(
        R"({ "to": "angry", "when": [ { "query": "decision.seconds_since_contact", "require": { "max": 0.1 } } ] })");
    StateWorld world(profile);
    (void)world.Agent();
    (void)world.Agent();
    world.StepWithAbilities(60);
    EXPECT_EQ(world.Log.Count(LogLevel::Warning, "state 'angry' can be stuck with nothing to do"), 1u);
    EXPECT_EQ(world.Log.Count(LogLevel::Warning, "'exit from calm to angry' wants 'decision.seconds_since_contact' within 0.1 s"), 1u);
    EXPECT_EQ(world.Log.Warnings().size(), 2u);

    StateWorld apart(CalmAndAngry("", kWhenFar));
    (void)apart.Agent();
    apart.StepWithAbilities(20);
    EXPECT_EQ(apart.Log.Count(LogLevel::Warning, "nothing leads to state 'angry'"), 1u);
}

TEST(DecisionStates, AVariantChangesATacticInAStateByTheirNames)
{
    DataFieldSchema schema;
    AuthoredValueTraits<DecisionProfile>::Describe(schema);
    const JsonValue brute = *JsonParse(CalmAndAngry(kWhenNear, kWhenFar));
    const JsonValue change = *JsonParse(R"({ "name": "slow brute", "states": { "angry": { "tactics": { "rush": { "hold_for": 2 } } } } })");
    const CompositionLayerInput<JsonValue> base{ &brute, "brute", nullptr };
    CompositionReport report;
    const JsonValue slow = ComposeLayers<JsonValue>(&base, {}, { &change, "slow", nullptr }, { .Schema = &schema }, report);
    ASSERT_TRUE(report.Diagnostics.empty()) << report.Diagnostics.front().Message;

    DecisionProfile profile;
    std::string error;
    ASSERT_TRUE(CheckAndReadAuthoredData(slow, profile, error, "$")) << error;
    ASSERT_EQ(profile.States.size(), 2u);
    EXPECT_EQ(profile.States[1].Tactics.front().HoldFor, 2.0f);
    EXPECT_EQ(profile.States[1].Tactics.front().Tactic, kRush);
    EXPECT_EQ(profile.States[1].Exits.size(), 1u);
}

TEST(DecisionStates, AnEditOfItsProfileLeavesAnAgentInItsStateDoingWhatItDid)
{
    StateWorld world(CalmAndAngry(kWhenNear, kWhenFar));
    world.Mood.Near = 1.0f;
    const EntityId agent = world.Agent();
    world.StepWithAbilities(60);
    ASSERT_EQ(world.StateNameOf(agent), "angry") << world.Agents->Describe(agent);

    ASSERT_EQ(ReadProfile(CalmAndAngry(kWhenNear, kWhenFar, R"("decision_seconds": 0.1,)"), world.Profile), "");
    EXPECT_TRUE(world.Says(agent, "in state 'angry'"));
    world.StepWithAbilities(30);
    EXPECT_EQ(world.StateNameOf(agent), "angry") << world.Agents->Describe(agent);
    EXPECT_GT(world.StateOf(agent).StateSeconds, 1.0f);
    EXPECT_GT(world.StateOf(agent).OptionSeconds, 1.0f) << "it began again";
    EXPECT_TRUE(world.Ended.empty());
}

TEST(DecisionStates, ARecordOfTacticsThatHaveChangedSinceIsNotReadAsOfTheseOnes)
{
    StateWorld world(CalmAndAngry(kWhenNear, kWhenFar));
    const EntityId agent = world.Agent();
    world.StepWithAbilities(20);
    world.EditTactic(kRest, R"({ "ability": "asset://abilities/test/idle.sdata",
        "needs": [ { "query": "test.near", "require": { "max": 5 } } ] })");
    (void)world.Agents->OptionAt(world.Entities, world.Profile, 0);
    EXPECT_TRUE(world.Says(agent, "what it decides with has changed since")) << world.Agents->Describe(agent);
    world.StepWithAbilities(16);
    EXPECT_TRUE(world.Says(agent, "calm/rest: score")) << world.Agents->Describe(agent);
}

TEST(DecisionStates, AnAgentGivenAnotherProfileStartsInThatOnesFirstState)
{
    StateWorld world(CalmAndAngry(kWhenNear, kWhenFar));
    world.Mood.Near = 1.0f;
    const EntityId agent = world.Agent();
    world.StepWithAbilities(40);
    ASSERT_EQ(world.StateNameOf(agent), "angry") << world.Agents->Describe(agent);

    ASSERT_EQ(ReadProfile(CaughtAndCalm(kWhenFar), world.Profile), "");
    world.StepWithAbilities(16);
    EXPECT_EQ(world.StateNameOf(agent), "caught") << world.Agents->Describe(agent);
    EXPECT_TRUE(world.Says(agent, "it starts there")) << world.Agents->Describe(agent);
}

TEST(DecisionStates, AnAgentMovedElsewhereStartsAgainOnceAnAbilityThatCommitsHasEnded)
{
    StateWorld world(CaughtAndCalm(R"({ "to": "calm", "when": [ { "query": "test.near", "require": { "min": 1 } } ] })"));
    const EntityId agent = world.Agent();
    world.StepWithAbilities(20);
    ForgetDecisionPlace(world.Entities, agent);
    world.StepWithAbilities(60);
    EXPECT_FALSE(world.Decisions.StateSeconds(agent)) << "it decided while its ability held it";
    EXPECT_TRUE(IsAbilityLive(world.Entities, agent, world.Act));
    world.EndAbility(agent);
    world.StepWithAbilities(1);
    EXPECT_EQ(world.StateNameOf(agent), "caught") << world.Agents->Describe(agent);
}

TEST(DecisionStates, AnAgentGivenAProfileOthersAlreadyHaveIsNotHeldByWhatThatOneCommitsTo)
{
    // Its place in the list of tactics is that of "reel" in the other profile, which commits.
    StateWorld world(CalmAndAngry(kWhenNear, kWhenFar));
    ASSERT_EQ(ReadProfile(CaughtAndCalm(kWhenFar), world.OtherProfile), "");
    world.Mood.Near = 0.5f;
    world.OnOtherProfile.push_back(world.Agent());
    const EntityId agent = world.Agent();
    world.StepWithAbilities(30);
    ASSERT_TRUE(world.Says(agent, "in state 'calm'")) << world.Agents->Describe(agent);

    world.OnOtherProfile.push_back(agent);
    world.StepWithAbilities(30);
    EXPECT_EQ(world.StateOf(agent).State, 1u) << "it never moved to the profile: " << world.Agents->Describe(agent);
    EXPECT_TRUE(world.Says(agent, "in state 'calm'")) << world.Agents->Describe(agent);
    EXPECT_GT(world.StateOf(agent).OptionSeconds, 0.7f) << "it began again";
}

TEST(DecisionStates, AnAbilityThatEndsAsTheProfileChangesIsReportedByTheNameItHad)
{
    StateWorld world(CalmAndAngry(kWhenNear, kWhenFar));
    const EntityId agent = world.Agent();
    world.StepWithAbilities(30);
    world.EndAbility(agent);
    ASSERT_EQ(ReadProfile(CaughtAndCalm(kWhenFar), world.Profile), "");
    world.StepWithAbilities(16);
    EXPECT_EQ(world.Ended, std::vector<std::string>{ "rest" });
}
