#include "AllocationCounter.h"
#include "RunningLogicGraphs.h"
#include "../support/TurnedUps.h"

#include <authored/CosmeticVerbLog.h>
#include <logic/CounterVocabulary.h>
#include <world/GravityFrame.h>

// What a logic graph does as the ticks go by.

namespace
{
using Lines = std::vector<std::string>;

// One state "only" that begins at `begin` as it is entered.
std::string OneState(std::string_view steps, std::string_view more = {})
{
    return std::format(R"({{"slots": [{{"key": "door", "optional": true}}, {{"key": "doors", "most": 8, "optional": true}}],
        {} "states": [{{"key": "only", "steps": [{{"key": "begin", "on_enter": true, "next": "first"}}, {}]}}]}})",
                       more, steps);
}

std::string Open(std::string_view key, double amount, std::string_view next = {})
{
    return std::format(R"({{"key": "{}", "verb": "test.open", "arguments": {{"target": {{"port": "self"}}, "amount": {}}}{}}})",
                       key, amount, next.empty() ? std::string() : std::format(R"(, "next": "{}")", next));
}

std::string Lamp(std::string_view key, double amount)
{
    return std::format(R"({{"key": "{}", "hold": "test.lamp", "arguments": {{"target": {{"port": "self"}}, "amount": {}}}}})",
                       key, amount);
}
} // namespace

TEST(LogicGraphRun, WaitsForAsLongAsItSaysAndGoesOn)
{
    RunningLogicGraphs world;
    (void)world.Place(OneState(Open("first", 1, "pause") + R"(, {"key": "pause", "wait": 0.3, "next": "then"}, )" + Open("then", 2)));
    world.Tick();
    EXPECT_EQ(world.Amounts(), (std::vector<double>{ 1 }));
    world.Tick(2);
    EXPECT_EQ(world.Amounts(), (std::vector<double>{ 1 }));
    world.Tick();
    EXPECT_EQ(world.Amounts(), (std::vector<double>{ 1, 2 }));
    world.Tick(20);
    EXPECT_EQ(world.Amounts(), (std::vector<double>{ 1, 2 })) << "a flow that has ended does not come round";
}

TEST(LogicGraphRun, AWaitNeverPassesInTheTickItIsReached)
{
    RunningLogicGraphs world;
    (void)world.Place(OneState(
        R"({"key": "first", "wait": 0, "next": "until"},
           {"key": "until", "wait_until": [{"query": "test.ready"}], "next": "then"}, )" + Open("then", 1)));
    world.Tick(2);
    EXPECT_TRUE(world.Doors.Opened.empty()) << "what it waits for was so already";
    world.Tick();
    EXPECT_EQ(world.Doors.Opened.size(), 1u);
}

TEST(LogicGraphRun, AnEventGoesOnInTheNextTickAndEachOneCounts)
{
    RunningLogicGraphs world;
    const EntityId gate = world.Place(OneState(
        R"({"key": "first", "wait_for": "logic.signalled", "next": "count"}, )" + Open("count", 1, "first")));
    EXPECT_EQ(world.Signal(gate), 0u) << "it has not started";
    world.Tick();
    EXPECT_EQ(world.Signal(gate), 1u);
    EXPECT_TRUE(world.Doors.Opened.empty());
    world.Tick();
    EXPECT_EQ(world.Doors.Opened.size(), 1u);

    EXPECT_EQ(world.Signal(gate) + world.Signal(gate) + world.Signal(gate), 3u);
    world.Tick();
    EXPECT_EQ(world.Doors.Opened.size(), 4u) << "three in one tick are three";
    world.Tick(3);
    EXPECT_EQ(world.Doors.Opened.size(), 4u) << "and none is acted on twice";
}

TEST(LogicGraphRun, AStartThatIsRunningLetsItsEventPassOrBeginsAgain)
{
    const auto opened = [](std::string_view ifRunning) {
        RunningLogicGraphs world;
        const EntityId gate = world.Place(std::format(
            R"({{"states": [{{"key": "only", "steps": [
                {{"key": "on", "on_signal": "Test.Red", "if_running": "{}", "next": "say"}}, {},
                {{"key": "pause", "wait": 0.5, "next": "after"}}, {}]}}]}})",
            ifRunning, Open("say", 1, "pause"), Open("after", 2)));
        world.Tick();
        (void)world.Signal(gate);
        world.Tick(3);
        (void)world.Signal(gate);
        world.Tick(5);
        std::vector<double> before = world.Amounts();
        world.Tick(5);
        before.push_back(-1);
        for (const double amount : world.Amounts())
            before.push_back(amount);
        return before;
    };
    EXPECT_EQ(opened("ignore"), (std::vector<double>{ 1, 2, -1, 1, 2 }));
    EXPECT_EQ(opened("restart"), (std::vector<double>{ 1, 1, -1, 1, 1, 2 }));
}

TEST(LogicGraphRun, TakesTheFirstExitThatIsOpenAndHearsNothingFromBeforeItsState)
{
    RunningLogicGraphs world;
    const EntityId gate = world.Place(R"({"states": [
        {"key": "one", "exits": [
            {"key": "blue", "on_event": "logic.signalled", "with": {"signal": {"tag": "Lift.Stop"}}, "to": "three"},
            {"key": "red", "on_event": "logic.signalled", "with": {"signal": {"tag": "Test.Red"}}, "to": "two"}]},
        {"key": "two", "exits": [{"key": "back", "on_event": "logic.signalled", "to": "one"}]},
        {"key": "three"}]})");
    world.Tick();
    EXPECT_EQ(world.StateOf(gate), "one");
    (void)world.Signal(gate, "Test.Red");
    (void)world.Signal(gate, "Test.Red");
    world.Tick();
    EXPECT_EQ(world.StateOf(gate), "two");
    world.Tick();
    EXPECT_EQ(world.StateOf(gate), "two") << "the second came before it was in this state";
    (void)world.Signal(gate);
    world.Tick();
    (void)world.Signal(gate, "Test.Red");
    (void)world.Signal(gate, "Lift.Stop");
    world.Tick();
    EXPECT_EQ(world.StateOf(gate), "three") << "by the order of the exits, not of what happened";
}

TEST(LogicGraphRun, KeepsWhatTwoStatesBothHoldAndLetsTheRestGo)
{
    RunningLogicGraphs world;
    const EntityId gate = world.Place(std::format(
        R"({{"states": [
            {{"key": "one", "holds": [{}, {}], "exits": [{{"key": "on", "on_event": "logic.signalled", "to": "two"}}]}},
            {{"key": "two", "holds": [{}, {}], "exits": [{{"key": "done", "on_event": "logic.signalled", "end": true}}]}}]}})",
        Lamp("same", 1), Lamp("old", 2), Lamp("new", 3), Lamp("still", 1)));
    world.Tick();
    EXPECT_EQ(world.Lamps.TimesTaken, 2u);
    (void)world.Signal(gate);
    world.Tick();
    ASSERT_EQ(world.StateOf(gate), "two");
    EXPECT_EQ(world.Lamps.TimesTaken, 3u) << "the lamp both hold never went out";
    EXPECT_EQ(world.Lamps.TimesLetGo, 1u);
    EXPECT_EQ(world.Lamps.Held.size(), 2u);
    (void)world.Signal(gate);
    world.Tick();
    EXPECT_EQ(world.StateOf(gate), "ended");
    EXPECT_TRUE(world.Lamps.Held.empty());
    EXPECT_EQ(world.Verbs->LeasesHeld(), 0u);
}

TEST(LogicGraphRun, AHoldHandedOnIsGivenWhatItsNewStepIsGiven)
{
    RunningLogicGraphs world;
    const EntityId door = world.Named(0x21);
    const EntityId gate = world.Place(R"({"slots": [{"key": "door"}],
        "variables": [{"key": "n", "type": "number", "starts": 1}, {"key": "who", "type": "entity", "starts": {"slot": "door"}}],
        "states": [
            {"key": "one", "holds": [{"key": "lit", "hold": "test.lamp", "arguments": {"target": {"slot": "door"}, "amount": 1}}],
             "exits": [{"key": "on", "on_event": "logic.signalled", "to": "two"}]},
            {"key": "two", "holds": [{"key": "lit", "hold": "test.lamp", "arguments": {"target": {"slot": "door"}, "amount": {"variable": "n"}}}],
             "exits": [{"key": "on", "on_event": "logic.signalled", "to": "three"}]},
            {"key": "three", "holds": [{"key": "lit", "hold": "test.lamp", "arguments": {"amount": {"variable": "n"}, "target": {"variable": "who"}}}]}]})",
        { SlotNamed("door", { 0x21 }) });
    world.Tick();
    for (const char* state : { "two", "three" })
    {
        (void)world.Signal(gate);
        world.Tick();
        ASSERT_EQ(world.StateOf(gate), state);
        EXPECT_EQ(world.Lamps.TimesTaken, 1u) << "the same lamp, however it is asked for";
    }
    EXPECT_EQ(world.Lamps.Targets(), std::vector{ door });

    // With its entity gone it is refused for that, not for how it was asked.
    world.Entities.DestroyEntity(door);
    world.Tick();
    ASSERT_TRUE(world.Lamps.Held.empty());
    EXPECT_NE(world.DidOn(gate).back().find("unresolved reference 'target'"), std::string::npos) << world.DidOn(gate).back();
}

TEST(LogicGraphRun, WhatIsPlacedAfterAnEditThatDoesNotCompileRunsTheLastOneThatDid)
{
    constexpr std::string_view kEdited = "asset://graphs/edited.sdata";
    RunningLogicGraphs world;
    ASSERT_EQ(world.Load(kEdited, OneState(Open("first", 1))), "");
    const EntityId before = world.PlaceLoaded(kEdited);
    world.Tick();
    ASSERT_EQ(world.Load(kEdited, OneState(R"({"key": "first", "verb": "test.nothing"})")), "");
    world.Tick();
    const EntityId after = world.PlaceLoaded(kEdited);
    world.Tick();
    EXPECT_EQ(world.StateOf(before), world.StateOf(after));
    EXPECT_NE(world.StateOf(after), "none");
}

TEST(LogicGraphRun, WhatHasOnePlacePassesFromAStateToTheNext)
{
    RunningLogicGraphs world;
    world.Lamps.OnePlace = true;
    const EntityId gate = world.Place(std::format(
        R"({{"states": [
            {{"key": "one", "holds": [{}], "exits": [{{"key": "on", "on_event": "logic.signalled", "to": "two"}}]}},
            {{"key": "two", "holds": [{}]}}]}})",
        Lamp("mine", 1), Lamp("mine_too", 2)));
    world.Tick();
    (void)world.Signal(gate);
    world.Tick();
    ASSERT_EQ(world.Lamps.Held.size(), 1u) << "the first let go before the second asked";
    EXPECT_EQ(world.Lamps.Held.front().Amount, 2.0);
}

TEST(LogicGraphRun, WaitsForWhatItHoldsToCompleteOrFail)
{
    for (const auto& [stands, says] : { std::pair{ LeaseStanding::Completed, 1.0 }, std::pair{ LeaseStanding::Failed, 2.0 } })
    {
        RunningLogicGraphs world;
        const EntityId gate = world.Place(OneState(
            R"({"key": "first", "hold": "test.task", "arguments": {"target": {"port": "self"}}, "next": "gone"},
               {"key": "gone", "wait_hold": "first", "next": "well", "failed": "badly"}, )" + Open("well", 1) + ", " + Open("badly", 2)));
        world.Tick(5);
        EXPECT_EQ(world.Tasks.Targets(), (std::vector<EntityId>{ gate }));
        EXPECT_TRUE(world.Doors.Opened.empty());
        world.Tasks.SetAll(stands);
        world.Tick();
        EXPECT_EQ(world.Amounts(), (std::vector<double>{ says }));
        EXPECT_EQ(world.Tasks.Held.size(), 1u) << "it is held until the state ends all the same";
    }
}

TEST(LogicGraphRun, AHoldThatIsRefusedGoesTheWayOfFailed)
{
    RunningLogicGraphs world;
    world.Tasks.Answer = VerbAdmission::Refused;
    const EntityId gate = world.Place(OneState(
        R"({"key": "first", "hold": "test.task", "arguments": {"target": {"port": "self"}}, "next": "well", "failed": "badly"}, )"
        + Open("well", 1) + ", " + Open("badly", 2)));
    world.Tick();
    EXPECT_EQ(world.Amounts(), (std::vector<double>{ 2 }));
    EXPECT_TRUE(std::ranges::any_of(world.DidOn(gate), [](const std::string& line) {
        return line.starts_with("only/first (test.task)") && Says(line, "refused");
    }));
}

TEST(LogicGraphRun, TheHistorySaysWhichConditionKeptItFromGoingOn)
{
    RunningLogicGraphs world;
    world.Doors.Ready = false;
    const EntityId gate = world.Place(OneState(
        R"({"key": "first", "if": [{"query": "test.ready"}], "then": "well", "else": "pick"},
           {"key": "pick", "choose": "first", "options": [{"when": [{"query": "test.ready"}], "do": "well"}, {"do": "badly"}]}, )"
        + Open("well", 1) + ", " + Open("badly", 2)));
    world.Tick();
    EXPECT_EQ(world.DidOn(gate), (Lines{ "started", "entered state only", "only/begin began", "only/first: condition 1 answered no",
                                         "only/first ran, and went on to only/pick",
                                         "only/pick (first) may not go on to only/well: condition 1 answered no",
                                         "only/pick (first) ran, and went on to only/badly",
                                         "only/badly (test.open) ran, and went on to its end" }));
}

TEST(LogicGraphRun, TheHistoryFollowsAFlowThroughWhatItStarts)
{
    RunningLogicGraphs world;
    ASSERT_EQ(world.Load("asset://graphs/inner.sdata", R"({"states": [{"key": "one", "steps": [
        {"key": "begin", "on_enter": true, "next": "end"}, {"key": "end", "end": true}]}]})"), "");
    const EntityId gate = world.Place(OneState(
        R"({"key": "first", "all_of": ["held", "inside"], "next": "say"},
           {"key": "held", "hold": "test.lamp", "arguments": {"target": {"port": "self"}}},
           {"key": "inside", "graph": {"data": "asset://graphs/inner.sdata"}}, )" + Open("say", 1)));
    world.Tick();
    EXPECT_EQ(world.DidOn(gate), (Lines{ "started", "entered state only", "only/begin began",
                                         "only/first waits for what it begins", "only/first began only/held",
                                         "only/first began only/inside", "only/held (test.lamp) took hold",
                                         "only/held (test.lamp) went on to its end",
                                         "only/inside (asset://graphs/inner.sdata) started its graph",
                                         "entered state only/inside/one", "only/inside/one/begin began",
                                         "only/inside/one/end ran, and went on to its end",
                                         "the graph of only/inside ended",
                                         "only/inside (asset://graphs/inner.sdata) saw its graph end",
                                         "only/first saw everything it began end",
                                         "only/say (test.open) ran, and went on to its end" }));
}

TEST(LogicGraphRun, TheHistorySaysWhichOfAListEachStepRanFor)
{
    RunningLogicGraphs world;
    const std::array doors{ world.Entities.CreateEntity(), world.Entities.CreateEntity() };
    const EntityId gate = world.Place(
        OneState(R"({"key": "first", "for_each": "doors", "as": "one", "do": "pause"}, {"key": "pause", "wait": 0.1})"),
        { SlotGiven("doors", { doors[0], doors[1] }) });
    world.Tick(2);
    const Lines did = world.DidOn(gate);
    for (const char* said : { "only/pause #1 began to wait", "only/pause #2 began to wait",
                              "only/pause #2 waited long enough", "only/first (doors) is through its list" })
        EXPECT_EQ(std::ranges::count(did, said), 1) << said << testing::PrintToString(did);
}

TEST(LogicGraphRun, TheHistorySaysWhatIsHeldOnAndWhatIsLetGo)
{
    RunningLogicGraphs world;
    const EntityId gate = world.Place(std::format(
        R"({{"states": [
            {{"key": "one", "holds": [{}, {}], "exits": [{{"key": "on", "on_event": "logic.signalled", "to": "two"}}]}},
            {{"key": "two", "holds": [{}]}}]}})",
        Lamp("same", 1), Lamp("old", 2), Lamp("still", 1)));
    world.Tick();
    (void)world.Signal(gate);
    world.Tick();
    world.Entities.RemoveComponent<LogicGraph>(gate);
    world.Tick();
    EXPECT_EQ(world.DidOn(gate), (Lines{ "started", "entered state one", "one/same (test.lamp) took hold",
                                         "one/old (test.lamp) took hold", "left state one by exit 'on'",
                                         "entered state two", "one/same (test.lamp) is held on in the next state",
                                         "two/still (test.lamp) is held", "one/old (test.lamp) is held no more",
                                         "two/still (test.lamp) is held no more", "was stopped" }));
}

TEST(LogicGraphRun, AHistoryThatBeginsAgainSaysWhereEverythingAlreadyIs)
{
    RunningLogicGraphs world;
    const auto graph = [](double seconds) {
        return OneState(std::format(
            R"({{"key": "first", "hold": "test.lamp", "arguments": {{"target": {{"port": "self"}}}}, "next": "pause"}},
               {{"key": "pause", "wait": {}}})", seconds));
    };
    ASSERT_EQ(world.Load("asset://graphs/edited.sdata", graph(8)), "");
    const EntityId gate = world.PlaceLoaded("asset://graphs/edited.sdata");
    world.Tick();
    ASSERT_EQ(world.Load("asset://graphs/edited.sdata", graph(9)), "");
    world.Tick();
    const Lines did = world.DidOn(gate);
    const auto back = std::ranges::find(did, "goes on from where it was");
    EXPECT_EQ(Lines(back, did.end()), (Lines{ "goes on from where it was", "is in state only", "only/pause is waiting",
                                              "only/first (test.lamp) is held" }))
        << testing::PrintToString(did);
}

TEST(LogicGraphRun, TheHistorySaysWhyAnEventWasTurnedAway)
{
    RunningLogicGraphs world;
    world.Doors.Ready = false;
    const EntityId gate = world.Place(R"({"states": [{"key": "shut",
        "exits": [{"key": "called", "on_event": "logic.signalled", "with": {"signal": {"tag": "Test.Red"}}, "when": [{"query": "test.ready"}], "end": true}],
        "steps": [{"key": "again", "on_event": "logic.signalled", "when": [{"query": "test.ready"}], "next": "wait"},
                  {"key": "wait", "wait": 1}]}]})");
    world.Tick();
    (void)world.Signal(gate);
    (void)world.Signal(gate, "Storm.Calm");
    world.Tick();
    const Lines did = world.DidOn(gate);
    EXPECT_EQ(std::ranges::count(did, "exit 'called' of state shut turned its event away: condition 1 answered no"), 1)
        << "another signal is not the one it listens for";
    EXPECT_EQ(std::ranges::count_if(did, [](const std::string& line) {
        return line.starts_with("shut/again") && line.ends_with("turned its event away: condition 1 answered no");
    }), 2);
}

TEST(LogicGraphRun, AWaitThatTurnsAnEventAwayGoesOnWaitingAndTheNextOneIsStillAsked)
{
    RunningLogicGraphs world;
    world.Doors.Ready = false;
    const EntityId gate = world.Place(R"({"states": [{"key": "shut", "steps": [
        {"key": "begin", "on_enter": true, "next": "both"},
        {"key": "both", "all_of": ["strict", "other", "easy"]},
        {"key": "strict", "wait_for": "logic.signalled", "when": [{"query": "test.ready"}]},
        {"key": "other", "wait_for": "logic.signalled", "with": {"signal": {"tag": "Storm.Calm"}}},
        {"key": "easy", "wait_for": "logic.signalled"}]}]})");
    world.Tick();
    (void)world.Signal(gate);
    world.Tick(2);
    const auto count = [&](std::string_view key, std::string_view how) {
        return std::ranges::count_if(world.DidOn(gate), [&](const std::string& line) {
            return line.starts_with(key) && line.ends_with(how);
        });
    };
    EXPECT_EQ(count("shut/strict", "turned its event away: condition 1 answered no"), 1);
    EXPECT_EQ(count("shut/other", "turned its event away: condition 1 answered no"), 0) << "it waits for another signal";
    EXPECT_EQ(count("shut/easy", "heard what it waited for"), 1);
    world.Doors.Ready = true;
    (void)world.Signal(gate);
    world.Tick();
    EXPECT_EQ(count("shut/strict", "heard what it waited for"), 1);
}

TEST(LogicGraphRun, TheHistorySaysHowAWaitEnded)
{
    for (const auto& [stands, says] : { std::pair{ LeaseStanding::Completed, "only/gone (first) saw only/first complete" },
                                        std::pair{ LeaseStanding::Failed, "only/gone (first) saw only/first fail" } })
    {
        RunningLogicGraphs world;
        const EntityId gate = world.Place(OneState(
            R"({"key": "first", "hold": "test.task", "arguments": {"target": {"port": "self"}}, "next": "gone"},
               {"key": "gone", "wait_hold": "first", "next": "told", "failed": "told"},
               {"key": "told", "wait_for": "logic.signalled", "next": "until"},
               {"key": "until", "wait_until": [{"query": "test.ready"}], "next": "time"}, {"key": "time", "wait": 0.1})"));
        world.Tick();
        world.Tasks.SetAll(stands);
        world.Tick();
        (void)world.Signal(gate);
        world.Tick(4);
        const Lines did = world.DidOn(gate);
        const auto said = [&](std::string_view key, std::string_view how) {
            return std::ranges::any_of(did, [&](const std::string& line) { return line.starts_with(key) && line.ends_with(how); });
        };
        EXPECT_EQ(std::ranges::count(did, says), 1) << testing::PrintToString(did);
        EXPECT_TRUE(said("only/told", "heard what it waited for") && said("only/until", "saw its conditions hold")
                    && said("only/time", "waited long enough"))
            << testing::PrintToString(did);
    }
}

TEST(LogicGraphRun, TheHistorySaysWhatStoppedAFlow)
{
    RunningLogicGraphs world;
    const EntityId gate = world.Place(R"({"states": [
        {"key": "one", "exits": [{"key": "on", "on_event": "logic.signalled", "with": {"signal": {"tag": "Encounter.Done"}}, "to": "two"}], "steps": [
            {"key": "begin", "on_enter": true, "next": "race"},
            {"key": "race", "first_of": [{"do": "short"}, {"do": "long"}], "next": "rest"},
            {"key": "short", "wait": 0.1}, {"key": "long", "wait": 9}, {"key": "rest", "wait": 9},
            {"key": "told", "on_signal": "Test.Red", "if_running": "restart", "next": "told_rest"}, {"key": "told_rest", "wait": 9}]},
        {"key": "two", "steps": [{"key": "begin", "on_enter": true, "next": "rest"}, {"key": "rest", "wait": 9}]}]})");
    world.Tick(3);
    (void)world.Signal(gate);
    world.Tick();
    (void)world.Signal(gate);
    world.Tick();
    (void)world.Signal(gate, "Encounter.Done");
    world.Tick();
    world.Entities.RemoveComponent<LogicGraph>(gate);
    world.Tick();
    const Lines did = world.DidOn(gate);
    for (const auto& [key, why] : { std::pair{ "one/long", "another was first" }, std::pair{ "one/told_rest", "it began again" },
                                    std::pair{ "one/rest", "its state was left" }, std::pair{ "two/rest", "the graph was stopped" } })
        EXPECT_EQ(std::ranges::count_if(did, [&](const std::string& line) {
            return line.starts_with(key) && line.ends_with(std::format("was stopped: {}", why));
        }), 1) << key << testing::PrintToString(did);
}

TEST(LogicGraphRun, AFlowThatLeavesByItsOwnStepIsNotSaidToBeStopped)
{
    RunningLogicGraphs world;
    const EntityId gate = world.Place(R"({"states": [
        {"key": "one", "steps": [{"key": "begin", "on_enter": true, "next": "go"}, {"key": "go", "go_to": "two"}]},
        {"key": "two", "steps": [{"key": "begin", "on_enter": true, "next": "end"}, {"key": "end", "end": true}]}]})");
    world.Tick(3);
    EXPECT_EQ(world.StateOf(gate), "ended");
    EXPECT_TRUE(std::ranges::none_of(world.DidOn(gate), [](const std::string& line) { return Says(line, "stopped"); }));
}

TEST(LogicGraphRun, AHoldEndsWithTheStepItIsHeldUntil)
{
    RunningLogicGraphs world;
    (void)world.Place(OneState(
        R"({"key": "first", "hold": "test.lamp", "arguments": {"target": {"port": "self"}}, "until": "pause", "next": "pause"},
           {"key": "pause", "wait": 0.2, "next": "after"}, {"key": "after", "wait": 9})"));
    world.Tick(2);
    EXPECT_EQ(world.Lamps.Held.size(), 1u);
    world.Tick();
    EXPECT_TRUE(world.Lamps.Held.empty());
}

TEST(LogicGraphRun, StartsEachOfAListTogetherOrInTurn)
{
    const std::string_view each = R"({{"key": "first", "for_each": "doors", "as": "one", "in_turn": {}, "do": "open", "next": "all"}},
        {{"key": "open", "verb": "test.open", "arguments": {{"target": {{"result": "one"}}, "amount": 1}}, "next": "pause"}},
        {{"key": "pause", "wait": 0.1}}, {})";
    for (const bool inTurn : { false, true })
    {
        RunningLogicGraphs world;
        const std::array doors{ world.Entities.CreateEntity(), world.Entities.CreateEntity(), world.Entities.CreateEntity() };
        const std::string last = Open("all", 9);
        (void)world.Place(OneState(std::vformat(each, std::make_format_args(inTurn, last))),
                          { SlotGiven("doors", { doors[0], doors[1], doors[2] }) });
        world.Tick();
        EXPECT_EQ(world.Doors.Opened.size(), inTurn ? 1u : 3u);
        world.Tick(inTurn ? 3 : 1);
        ASSERT_EQ(world.Doors.Opened.size(), 4u);
        for (std::size_t i = 0; i < doors.size(); ++i)
            EXPECT_EQ(world.Doors.Opened[i].Target, doors[i]);
        EXPECT_EQ(world.Doors.Opened[3].Amount, 9.0) << "once every one has ended";
    }
}

TEST(LogicGraphRun, TheFirstToEndCancelsTheOthersAndWhatTheyHold)
{
    RunningLogicGraphs world;
    const EntityId gate = world.Place(OneState(
        R"({"key": "first", "first_of": [{"do": "told", "then": "won"}, {"do": "lit", "then": "lost"}]},
           {"key": "told", "wait_for": "logic.signalled"},
           {"key": "lit", "hold": "test.lamp", "arguments": {"target": {"port": "self"}}, "next": "late"},
           {"key": "late", "wait": 1}, )" + Open("won", 1) + ", " + Open("lost", 2)));
    world.Tick(3);
    EXPECT_EQ(world.Lamps.Held.size(), 1u);
    (void)world.Signal(gate);
    world.Tick();
    EXPECT_EQ(world.Amounts(), (std::vector<double>{ 1 }));
    EXPECT_TRUE(world.Lamps.Held.empty());
    world.Tick(20);
    EXPECT_EQ(world.Amounts(), (std::vector<double>{ 1 }));
}

TEST(LogicGraphRun, RunsAnotherGraphWholeWithSlotsAndSettingsOfItsOwn)
{
    RunningLogicGraphs world;
    ASSERT_EQ(world.Load("asset://graphs/inner.sdata", R"({
        "parameters": [{"key": "amount", "default": 1}], "slots": [{"key": "target"}],
        "states": [{"key": "one", "steps": [
            {"key": "begin", "on_enter": true, "next": "pause"}, {"key": "pause", "wait": 0.1, "next": "open"},
            {"key": "open", "verb": "test.open", "arguments": {"target": {"slot": "target"}, "amount": {"param": "amount"}}, "next": "end"},
            {"key": "end", "end": true}]}]})"), "");
    const EntityId door = world.Entities.CreateEntity();
    const EntityId gate = world.Place(OneState(
        R"({"key": "first", "all_of": ["near", "far"], "next": "again"},
           {"key": "near", "graph": {"data": "asset://graphs/inner.sdata"}, "slots": {"target": {"slot": "door"}}},
           {"key": "far", "graph": {"data": "asset://graphs/inner.sdata"}, "slots": {"target": {"port": "self"}},
            "parameters": [{"key": "amount", "value": 5}]},
           {"key": "again", "wait": 0, "next": "first"})"), { SlotGiven("door", { door }) });
    world.Tick(2);
    ASSERT_EQ(world.Doors.Opened.size(), 2u);
    EXPECT_EQ(world.Doors.Opened[0].Target, door);
    EXPECT_EQ(world.Doors.Opened[1].Target, gate);
    EXPECT_EQ(world.Amounts(), (std::vector<double>{ 1, 5 }));
    world.Tick(3);
    EXPECT_EQ(world.Doors.Opened.size(), 4u) << "it can be run again once it has ended";
}

TEST(LogicGraphRun, AFlowThatComesToAGraphStillRunningEnds)
{
    RunningLogicGraphs world;
    ASSERT_EQ(world.Load("asset://graphs/inner.sdata", R"({"states": [{"key": "one", "steps": [
        {"key": "begin", "on_enter": true, "next": "pause"}, {"key": "pause", "wait": 0.5, "next": "end"},
        {"key": "end", "end": true}]}]})"), "");
    const EntityId gate = world.Place(OneState(
        R"({"key": "first", "graph": {"data": "asset://graphs/inner.sdata"}, "next": "say"},
           {"key": "again", "on_signal": "Test.Red", "next": "first"}, )" + Open("say", 1)));
    world.Tick();
    EXPECT_EQ(world.Signal(gate), 1u);
    world.Tick();
    const Lines did = world.DidOn(gate);
    EXPECT_EQ(std::ranges::count(did, "entered state only/first/one"), 1) << "it is not begun again";
    EXPECT_TRUE(std::ranges::any_of(did, [](const std::string& line) { return Says(line, "was still running"); }));
    world.Tick(8);
    EXPECT_EQ(world.Amounts(), (std::vector<double>{ 1 }));
    EXPECT_TRUE(std::ranges::all_of(world.System->RunOf(gate)->Flows, [](const LogicFlow& flow) {
        return flow.Is == LogicFlow::Status::Free;
    })) << "no flow waits for it any more";

    (void)world.Signal(gate);
    world.Tick(8);
    EXPECT_EQ(world.Amounts(), (std::vector<double>{ 1, 1 })) << "it can be run again once it has ended";
}

TEST(LogicGraphRun, OneWhoseVerbEndsItsOwnEntityStopsAtTheNextWaitAndLetsGo)
{
    RunningLogicGraphs world;
    const EntityId gate = world.Place(R"({"states": [{"key": "only", "holds": [)" + Lamp("lit", 1) + R"(], "steps": [
        {"key": "begin", "on_enter": true, "next": "pause"}, {"key": "pause", "wait": 0, "next": "first"}, )"
        + Open("first", 1, "later") + R"(, {"key": "later", "wait": 0, "next": "say"}, )" + Open("say", 2) + "]}]}");
    world.Tick();
    ASSERT_EQ(world.Lamps.Held.size(), 1u);
    world.Doors.WhenOpened = [&](EntityId target) { world.Entities.DestroyEntity(target); };
    world.Tick(4);
    EXPECT_EQ(world.Amounts(), (std::vector<double>{ 1 }));
    EXPECT_EQ(world.System->RunOf(gate), nullptr);
    EXPECT_TRUE(world.Lamps.Held.empty());
}

TEST(LogicGraphRun, AConditionThatCannotBeToldGoesItsOwnWay)
{
    RunningLogicGraphs world;
    world.Doors.Known = AuthoredQueryStatus::NotYetKnown;
    (void)world.Place(OneState(
        R"({"key": "first", "if": [{"query": "test.ready"}], "then": "yes", "else": "no", "unknown": "ask"}, )"
        + Open("yes", 1) + ", " + Open("no", 2)
        + R"(, {"key": "ask", "wait_until": [{"query": "test.ready"}], "next": "told"}, )" + Open("told", 3)));
    world.Tick(4);
    EXPECT_TRUE(world.Doors.Opened.empty());
    world.Doors.Known = AuthoredQueryStatus::Value;
    world.Tick();
    EXPECT_EQ(world.Amounts(), (std::vector<double>{ 3 }));
}

TEST(LogicGraphRun, SeesWhatIsAwayAndTakesItsHoldOnceItComes)
{
    RunningLogicGraphs world;
    const std::string held = OneState(
        R"({"key": "first", "hold": "test.lamp", "arguments": {"target": {"slot": "door"}}, "next": "well", "failed": "badly"}, )"
        + Open("well", 1) + ", " + Open("badly", 2));
    (void)world.Place(held, { SlotNamed("door", { 0x77 }) });
    world.Tick(3);
    EXPECT_TRUE(world.Lamps.Held.empty());
    const EntityId door = world.Named(0x77);
    world.Tick();
    EXPECT_EQ(world.Lamps.Targets(), (std::vector<EntityId>{ door }));

    // Its zone goes, and comes back with another handle.
    {
        const PersistentEntityIndex::Leaving leaving(&world.Entities.GetResource<PersistentEntityIndex>());
        world.Entities.DestroyEntity(door);
    }
    world.Tick();
    EXPECT_TRUE(world.Lamps.Held.empty());
    const EntityId back = world.Named(0x77);
    world.Tick();
    EXPECT_EQ(world.Lamps.Targets(), (std::vector<EntityId>{ back }));

    world.Entities.DestroyEntity(back);
    (void)world.Place(held, { SlotNamed("door", { 0x77 }) });
    world.Tick();
    EXPECT_EQ(world.Amounts(), (std::vector<double>{ 1, 2 })) << "one that has ended is not waited for";
}

TEST(LogicGraphRun, ReportsASlotThatIsNeededAndNotGiven)
{
    RunningLogicGraphs world;
    const EntityId gate = world.Place(R"({"slots": [{"key": "door"}], "states": [{"key": "one"}]})");
    world.Tick(3);
    EXPECT_EQ(std::ranges::count(world.DidOn(gate), "slot 'door' is not given"), 1);
    EXPECT_TRUE(world.Log.Count("slot 'door' is not given") > 0);
    SetEntitySlots(world.Entities, gate, std::array{ SlotGiven("door", { gate, gate }) });
    world.Tick(3);
    EXPECT_EQ(std::ranges::count(world.DidOn(gate), "slot 'door' is given more than it takes"), 1);
}

TEST(LogicGraphRun, TwoThatSignalEachOtherEndTheSameWhicheverRunsFirst)
{
    // Each tells the other and counts what it is told, for as long as it is told.
    const auto play = [](std::uint64_t first, std::uint64_t second) {
        RunningLogicGraphs world;
        const auto tells = [](double amount) {
            return OneState(R"({"key": "first", "signal": "Test.Red", "at": {"slot": "door"}, "next": "told"},
                {"key": "told", "wait_for": "logic.signalled", "next": "count"}, )" + Open("count", amount, "first"));
        };
        (void)world.Place(tells(1), { SlotNamed("door", { second }) }, first);
        (void)world.Place(tells(2), { SlotNamed("door", { first }) }, second);
        std::vector<std::vector<double>> ticks;
        for (int i = 0; i < 6; ++i)
        {
            world.Doors.Opened.clear();
            world.Tick();
            std::ranges::sort(ticks.emplace_back(world.Amounts()));
        }
        return ticks;
    };
    const auto oneFirst = play(0x10, 0x20);
    EXPECT_EQ(oneFirst, play(0x20, 0x10));
    EXPECT_EQ(oneFirst[1], (std::vector<double>{ 1, 2 })) << "each hears the other in the tick after";
}

TEST(LogicGraphRun, TheSameHappeningsInTwoWorldsLeadToTheSame)
{
    const auto play = [] {
        RunningLogicGraphs world;
        std::vector<EntityId> gates;
        for (std::uint64_t i = 0; i < 6; ++i)
            gates.push_back(world.Place(OneState(
                R"({"key": "first", "wait": {"between": [0.1, 0.9]}, "next": "which"},
                   {"key": "which", "choose": "shuffled", "options": [{"do": "a"}, {"do": "b"}, {"do": "first"}]}, )"
                + Open("a", 1, "first") + ", " + Open("b", 2, "first")), {}, 0x90 - i));
        std::vector<Lines> did;
        world.Tick(60);
        for (const EntityId gate : gates)
            did.push_back(world.DidOn(gate));
        return did;
    };
    const std::vector<Lines> once = play();
    EXPECT_EQ(once, play());
    EXPECT_NE(once[0], once[1]) << "each draws from its own seed";
}

TEST(LogicGraphSystem, GraphsWhoseTurnDoesNotComeRunFirstNextTickWithTheirEventsKept)
{
    RunningLogicGraphs world;
    const std::string counts = OneState(
        R"({"key": "first", "wait_for": "logic.signalled", "next": "count"}, )" + Open("count", 1, "first"));
    std::vector<EntityId> gates;
    for (std::uint64_t i = 1; i <= 3; ++i)
        gates.push_back(world.Place(counts, {}, i));
    world.Tick();
    world.System->SetStepBudget(1);
    for (const EntityId gate : gates)
        EXPECT_EQ(world.Signal(gate), 1u);
    const auto opened = [&] {
        std::vector<EntityId> targets;
        for (const TestOpened& door : world.Doors.Opened)
            targets.push_back(door.Target);
        return targets;
    };
    world.Tick();
    EXPECT_EQ(opened(), (std::vector<EntityId>{ gates[0] }));
    EXPECT_EQ(world.System->Counters().PutOff, 2u);
    EXPECT_TRUE(world.Log.Count("logic.graphs.step_budget") > 0);
    world.Tick();
    EXPECT_EQ(opened(), (std::vector<EntityId>{ gates[0], gates[1] })) << "those that waited go before the first";
    EXPECT_EQ(world.System->Counters().PutOff, 4u);
    world.Tick();
    EXPECT_EQ(opened(), gates);
    world.System->SetStepBudget(LogicGraphSystem::kStepBudget);
    world.Tick(2);
    EXPECT_TRUE(world.Log.Count("every graph has its turn again; 6 turns were put off") > 0);
    EXPECT_EQ(std::ranges::count(world.DidOn(gates[2]), "was put off to the next tick"), 1)
        << "once each time it falls behind, however long that lasts";
}

TEST(LogicGraphSystem, NoGraphWaitsForEverBehindBusyOnes)
{
    RunningLogicGraphs world;
    const std::string busy = OneState(Open("first", 1, "pause") + R"(, {"key": "pause", "wait": 0, "next": "first"})");
    std::vector<EntityId> gates;
    for (std::uint64_t i = 1; i <= 4; ++i)
        gates.push_back(world.Place(busy, {}, i));
    world.System->SetStepBudget(1);
    world.Tick(12);
    for (const EntityId gate : gates)
        EXPECT_EQ(std::ranges::count(world.Doors.Opened, gate, &TestOpened::Target), 3) << "every fourth tick is its own";
}

TEST(LogicGraphSystem, RefusesAnEventItHasNoRoomForAndTellsWhoeverAnnouncedIt)
{
    RunningLogicGraphs world;
    const EntityId gate = world.Place(OneState(
        R"({"key": "first", "wait_for": "logic.signalled", "next": "count"}, )" + Open("count", 1, "first")));
    world.Tick();
    world.System->SetEventCapacity(2);
    EXPECT_EQ(world.Signal(gate) + world.Signal(gate), 2u);
    const AuthoredEventReceipt full = world.Events->Announce(gate, LogicSignalled{ .Signal = world.Tags.FindTag("Test.Red") });
    EXPECT_EQ(full.Admitted, 0u);
    EXPECT_EQ(full.NoRoom, 1u);
    world.Tick();
    EXPECT_EQ(world.Doors.Opened.size(), 2u);
    EXPECT_EQ(world.System->Counters().EventsRefused, 1u);
    EXPECT_EQ(world.Signal(gate), 1u) << "there is room again";
}

TEST(LogicGraphSystem, OneThatSleepsKeepsItsHoldsAndDoesNotRunItsWaitsDown)
{
    RunningLogicGraphs world;
    const EntityId gate = world.Place(OneState(
        R"({"key": "first", "hold": "test.lamp", "arguments": {"target": {"port": "self"}}, "next": "pause"},
           {"key": "pause", "wait": 0.3, "next": "then"}, )" + Open("then", 1)));
    world.Tick(2);
    world.Sleep();
    world.Tick(20);
    EXPECT_EQ(world.Lamps.Held.size(), 1u);
    EXPECT_EQ(world.StateOf(gate), "only");
    world.Wake();
    world.Tick();
    EXPECT_TRUE(world.Doors.Opened.empty());
    world.Tick();
    EXPECT_EQ(world.Doors.Opened.size(), 1u);
}

TEST(LogicGraphSystem, LetsGoWhenItIsTakenOffAndWhereItIsNotTheAuthority)
{
    RunningLogicGraphs world;
    const std::string lit = std::format(R"({{"states": [{{"key": "one", "holds": [{}]}}]}})", Lamp("lamp", 1));
    const EntityId gate = world.Place(lit);
    const EntityId other = world.Place(lit);
    world.Tick();
    EXPECT_EQ(world.Lamps.Held.size(), 2u);
    world.Entities.RemoveComponent<LogicGraph>(gate);
    world.Tick();
    EXPECT_EQ(world.Lamps.Targets(), (std::vector<EntityId>{ other }));
    EXPECT_EQ(world.System->RunOf(gate), nullptr);

    world.Entities.SetResource(SimulationAuthority{ .Authoritative = false });
    world.Tick();
    EXPECT_TRUE(world.Lamps.Held.empty());
    EXPECT_EQ(world.Signal(other), 0u);
    world.Entities.SetResource(SimulationAuthority{ .Authoritative = true });
    world.Tick();
    EXPECT_EQ(world.Lamps.Targets(), (std::vector<EntityId>{ other }));
}

TEST(LogicGraphSystem, TwoPlacementsOfOneGraphHaveTheirOwnSettings)
{
    RunningLogicGraphs world;
    ASSERT_EQ(world.Load("asset://graphs/shared.sdata", R"({"parameters": [{"key": "amount", "default": 1}],
        "states": [{"key": "one", "steps": [{"key": "begin", "on_enter": true, "next": "open"},
            {"key": "open", "verb": "test.open", "arguments": {"target": {"port": "self"}, "amount": {"param": "amount"}}}]}]})"),
              "");
    AuthoredParameterValue seven;
    seven.Key = "amount";
    seven.Value = 7.0;
    (void)world.PlaceLoaded("asset://graphs/shared.sdata", {}, 1);
    (void)world.PlaceLoaded("asset://graphs/shared.sdata", {}, 2, { &seven, 1 });
    world.Tick();
    EXPECT_EQ(world.Amounts(), (std::vector<double>{ 1, 7 }));
}

TEST(LogicGraphSystem, AnEditedGraphGoesOnWhereItWasWithEverythingItHadHeard)
{
    RunningLogicGraphs world;
    const auto graph = [](double amount, std::string_view more = {}) {
        return OneState(R"({"key": "first", "wait_for": "logic.signalled", "next": "say"}, )" + Open("say", amount, "first")
                        + std::string(more));
    };
    ASSERT_EQ(world.Load("asset://graphs/edited.sdata", graph(1)), "");
    const EntityId gate = world.PlaceLoaded("asset://graphs/edited.sdata");
    world.Tick();
    ASSERT_EQ(world.Load("asset://graphs/edited.sdata", graph(2)), "");
    (void)world.Signal(gate);
    world.Tick();
    EXPECT_EQ(world.Amounts(), (std::vector<double>{ 2 })) << "with what it says now, and nothing missed";
    EXPECT_EQ(std::ranges::count(world.DidOn(gate), "started"), 1);

    ASSERT_EQ(world.Load("asset://graphs/edited.sdata",
                         graph(3, R"(, {"key": "also", "on_signal": "Lift.Stop"})")), "");
    world.Tick();
    (void)world.Signal(gate, "Lift.Stop");
    world.Tick();
    EXPECT_EQ(world.Amounts(), (std::vector<double>{ 2, 3 })) << "a step more changes nothing for those it had";
    EXPECT_EQ(std::ranges::count(world.DidOn(gate), "started"), 1);
    EXPECT_EQ(std::ranges::count(world.DidOn(gate), "goes on from where it was"), 2);
}

TEST(LogicGraphSystem, SaysWhoWouldAnswerAnEventNow)
{
    RunningLogicGraphs world;
    const EntityId button = world.Named(0x31);
    const EntityId wall = world.Named(0x32);
    const EntityId gate = world.Place(R"({"slots": [{"key": "button"}], "states": [
        {"key": "shut", "exits": [
            {"key": "pressed", "on_event": "logic.signalled", "at": {"slot": "button"}, "when": [{"query": "test.ready"}], "to": "open"},
            {"key": "alarm", "on_event": "counter.changed", "anywhere": true, "to": "open"}]},
        {"key": "open"}]})", { SlotNamed("button", { 0x31 }) });
    world.Tick();
    const auto answer = [&](EntityId at) {
        return world.Events->Availability(at, LogicSignalled{ .Signal = world.Tags.FindTag("Test.Red") }).Readiness;
    };
    EXPECT_EQ(answer(button), AuthoredEventReadiness::Available);
    EXPECT_EQ(answer(wall), AuthoredEventReadiness::Unanswered);
    EXPECT_EQ(answer(gate), AuthoredEventReadiness::Unanswered) << "it listens at the button, not at itself";
    EXPECT_EQ(world.Events->Availability(wall, CounterChanged{}).Readiness, AuthoredEventReadiness::Unanswered)
        << "whoever listens anywhere says nothing of this place";
    world.Doors.Ready = false;
    EXPECT_EQ(answer(button), AuthoredEventReadiness::Blocked);
    world.Doors.Ready = true;
    world.Sleep();
    EXPECT_EQ(answer(button), AuthoredEventReadiness::Unanswered) << "its zone runs no logic";
    world.Wake();
    EXPECT_EQ(world.Signal(button), 1u);
    world.Tick();
    ASSERT_EQ(world.StateOf(gate), "open");
    EXPECT_EQ(answer(button), AuthoredEventReadiness::Blocked) << "another state of it would";
    EXPECT_EQ(world.Events->OccurrencesHeld(), 0u);
}

TEST(LogicGraphSystem, SaysWhatEachIsWaitingFor)
{
    RunningLogicGraphs world;
    world.Doors.Ready = false;
    const EntityId gate = world.Place(R"({"slots": [{"key": "door"}], "states": [{"key": "shut",
        "exits": [{"key": "ready", "when": [{"query": "test.ready"}], "end": true}],
        "holds": [{"key": "lamp", "hold": "test.lamp", "arguments": {"target": {"slot": "door"}}}],
        "steps": [{"key": "begin", "on_enter": true, "next": "pause"}, {"key": "pause", "wait": 2}]}]})",
                                      { SlotNamed("door", { 0x99 }) });
    (void)world.Place(OneState(R"({"key": "first", "wait": 1})"));
    world.Tick(6);
    const std::vector<std::string> lines = world.System->DescribeWaiting(gate);
    ASSERT_EQ(lines.size(), 5u);
    EXPECT_EQ(lines[1], "  is in state shut");
    EXPECT_EQ(lines[2], "  leaves shut by 'ready' when condition 1: no;");
    EXPECT_EQ(lines[3], "  shut/pause waits 1.50 s more");
    EXPECT_EQ(lines[4], "  shut/lamp (test.lamp) waits for what it is on to be here");
    EXPECT_GT(world.System->DescribeWaiting().size(), lines.size());
}

TEST(LogicGraphSystem, SaysWhichSignalAFlowWaitsFor)
{
    RunningLogicGraphs world;
    const EntityId gate = world.Place(
        OneState(R"({"key": "first", "wait_for": "logic.signalled", "with": {"signal": {"tag": "Storm.Calm"}}})"));
    world.Tick();
    const std::vector<std::string> lines = world.System->DescribeWaiting(gate);
    ASSERT_EQ(lines.size(), 3u) << testing::PrintToString(lines);
    EXPECT_TRUE(Says(lines[2], "waits for 'logic.signalled' with signal Storm.Calm")) << lines[2];
}

TEST(LogicGraphSystem, SaysWhatAnEventIsToBeAskedAndThatAGraphRunsAnother)
{
    RunningLogicGraphs world;
    world.Doors.Ready = false;
    ASSERT_EQ(world.Load("asset://graphs/inner.sdata", R"({"states": [{"key": "one", "exits": [
        {"key": "told", "on_event": "logic.signalled", "end": true}]}]})"), "");
    const EntityId gate = world.Place(R"({"states": [{"key": "shut",
        "exits": [{"key": "called", "on_event": "logic.signalled", "as": "call", "end": true, "when": [
            {"query": "test.ready"}, {"gone": {"result": "call", "member": "instigator"}}]}],
        "steps": [{"key": "begin", "on_enter": true, "next": "inner"},
                  {"key": "inner", "graph": {"data": "asset://graphs/inner.sdata"}}]}]})");
    world.Tick();
    const std::vector<std::string> lines = world.System->DescribeWaiting(gate);
    const auto has = [&](std::string_view line) { return std::ranges::find(lines, line) != lines.end(); };
    EXPECT_TRUE(has("  leaves shut by 'called' on 'logic.signalled' when condition 1: no; condition 2: not known;"))
        << testing::PrintToString(lines);
    EXPECT_TRUE(has("  shut/inner waits for the graph it runs to end")) << testing::PrintToString(lines);
    EXPECT_TRUE(has("  leaves shut/inner/one by 'told' on 'logic.signalled'")) << testing::PrintToString(lines);
}

TEST(LogicGraphSystem, TellsWhichEventsWouldBringAGraphOnNow)
{
    RunningLogicGraphs world;
    const EntityId button = world.Named(0x20);
    const EntityId gate = world.Place(R"({"slots": [{"key": "button"}], "states": [
        {"key": "shut", "exits": [
            {"key": "called", "on_event": "logic.signalled", "with": {"signal": {"tag": "Storm.Calm"}}, "to": "open"}],
         "steps": [{"key": "pressed", "on_event": "sensor.interact", "at": {"slot": "button"}, "next": "pause"},
                   {"key": "pause", "wait": 9}]},
        {"key": "open", "steps": [{"key": "anywhere", "on_event": "sensor.interact", "anywhere": true}]}]})",
                                      { SlotNamed("button", { 0x20 }) });
    world.Tick();
    const AuthoredEventRegistry& events = world.Events->Registry();
    const std::vector<LogicGraphListening> shut = world.System->EventsListenedForBy(gate);
    ASSERT_EQ(shut.size(), 2u) << "and nothing of the state it is not in";
    EXPECT_EQ(shut[0].Event, events.Find("logic.signalled"));
    EXPECT_EQ(shut[0].At, gate) << "its own entity, where it names no other";
    EXPECT_NE(std::ranges::find(shut[0].With, AuthoredValue::Tag(world.Tags.FindTag("Storm.Calm"))), shut[0].With.end());
    EXPECT_EQ(shut[1].Event, events.Find("sensor.interact"));
    EXPECT_EQ(shut[1].At, button);
    EXPECT_FALSE(shut[1].Anywhere);
    EXPECT_TRUE(world.System->EventsListenedForBy(button).empty()) << "it runs no graph";
}

TEST(LogicGraphSystem, ASteadyTickAllocatesNothing)
{
    RunningLogicGraphs world;
    world.Doors.Ready = false;
    for (int i = 0; i < 8; ++i)
        (void)world.Place(std::format(
            R"({{"variables": [{{"key": "n", "type": "number", "starts": 1}}], "states": [{{"key": "one", "holds": [{}],
                "exits": [{{"key": "ready", "when": [{{"query": "test.ready"}}], "end": true}}],
                "steps": [{{"key": "begin", "on_enter": true, "next": "pause"}}, {{"key": "pause", "wait": 0.2, "next": "set"}},
                    {{"key": "set", "set": "n", "to": 2, "next": "pause"}},
                    {{"key": "told", "on_signal": "Test.Red", "next": "wait"}}, {{"key": "wait", "wait": 1}}]}}]}})",
            Lamp("lamp", 1)));
    world.Tick(50);
    const std::size_t before = AllocationCount();
    world.Tick(50);
    EXPECT_EQ(AllocationCount() - before, 0u);
}

// A graph runs on the authority alone, so what it shows is sent as a response's is.
TEST(LogicGraphSystem, WhatAGraphShowsIsSentWithTheWayItsEntityFalls)
{
    RunningLogicGraphs world;
    world.Entities.RegisterComponent<GravityFrame>();
    {
        VerbRegistrationScope verbs(*FindVerbRegistry(world.Entities), "test.show");
        VerbDefinition show;
        show.Name = "test.show";
        show.Scope = AuthoredScope::Cosmetic;
        show.Prediction = AuthoredPrediction::Presentation;
        show.Arguments.Children = { MakeDataField(DataFieldKind::Entity, "target", "Target") };
        (void)verbs.Declare(std::move(show));
        ASSERT_TRUE(verbs.Commit());
    }
    CosmeticVerbLog log;
    world.Verbs->SetWorld(&world.Entities);
    world.Verbs->SetCosmeticLog(&log);
    const GravityFrame wall = GravityFrameTurnedBy(TurnedByDegrees(0.0f, 0.0f, 90.0f));
    const EntityId shrine = world.Place(OneState(R"({"key": "first", "verb": "test.show", "arguments": {"target": {"port": "self"}}})"));
    world.Entities.AddComponent<GravityFrame>(shrine, wall);
    world.Tick();
    ASSERT_EQ(log.Records().size(), 1u);
    EXPECT_TRUE(SameFrameBytes(log.Records()[0].GravityFrame, wall));
}
