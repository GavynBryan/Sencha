#include "LogicGraphFixtures.h"
#include "LogicGraphWorld.h"

#include <audio/MusicTrack.h>
#include <camera/CameraShakeProfile.h>
#include <logic/graph/LogicGraphShape.h>
#include <logic/steps/LogicLimits.h>

#include <format>
#include <set>

// What the wires of a graph may be, what it is measured to need, and what it compiles to.

namespace
{
constexpr std::string_view kGraph = "asset://graphs/test.sdata";
constexpr std::string_view kInner = "asset://graphs/inner.sdata";

std::string States(std::string_view states)
{
    return std::format(R"({{"slots": [{{"key": "door"}}, {{"key": "doors", "most": 16}}], "states": [{}]}})", states);
}

// A state "only" of these steps, first of which is entered by "begin".
std::string Steps(std::string_view steps)
{
    return States(std::format(
        R"({{"key": "only", "steps": [{{"key": "begin", "on_enter": true, "next": "first"}}, {}]}})", steps));
}

std::string Signal(std::string_view key, std::string_view next = {})
{
    return std::format(R"({{"key": "{}", "signal": "Test.Red", "at": {{"port": "self"}}{}}})", key,
                       next.empty() ? std::string() : std::format(R"(, "next": "{}")", next));
}

// Steps one after another: `first`, then "s1" to "s<count - 1>".
std::string Chain(std::size_t count, std::string_view first = "first")
{
    std::string steps;
    for (std::size_t i = 0; i < count; ++i)
        steps += (i == 0 ? "" : ", ")
            + Signal(i == 0 ? std::string(first) : std::format("s{}", i), i + 1 < count ? std::format("s{}", i + 1) : "");
    return steps;
}

LogicGraphMeasure MeasureOf(std::string_view graph)
{
    LogicGraphWorld world;
    EXPECT_EQ(world.Load(kGraph, graph), "");
    const CompiledLogicGraph compiled = world.Compile(kGraph);
    EXPECT_TRUE(world.Errors.empty()) << world.Errors.front();
    return compiled.Measure;
}

std::string Problem(std::string_view graph)
{
    LogicGraphWorld world;
    return world.Load(kGraph, graph);
}
} // namespace

TEST(LogicGraphReading, SaysWhatIsWrongWithItsWires)
{
    const std::pair<std::string, std::string_view> wrong[] = {
        { Steps(R"({"key": "first", "wait": 1}, {"key": "first", "wait": 1})"), "'first' is already used" },
        { Steps(R"({"key": "first", "wait": 1, "next": "second"})"),
          "only/first: leads to 'second', which the state does not have" },
        { Steps(R"({"key": "first", "wait": 1, "next": "begin"})"), "where a flow of its own begins" },
        { Steps(R"({"key": "first", "wait": 1}, {"key": "lost", "wait": 1})"), "only/lost: nothing leads to it" },
        { Steps(R"({"key": "first", "go_to": "second"})"), "leads to state 'second', which the graph does not have" },
        { Steps(R"({"key": "first", "all_of": ["a", "b"], "next": "a"}, {"key": "a", "wait": 1}, {"key": "b", "wait": 1})"),
          "only/a: more than one branch leads to it" },
        { Steps(R"({"key": "first", "all_of": ["a", "b"]}, {"key": "a", "wait": 1, "next": "c"},
                   {"key": "b", "wait": 1, "next": "c"}, {"key": "c", "wait": 1})"),
          "only/c: more than one branch leads to it" },
        { States(R"({"key": "one"}, {"key": "two"})"), "two: nothing leads to this state" },
        { R"({"states": [{"key": "one"}], "start": "two"})", "it starts in state 'two', which it does not have" },
        { R"({"states": [{"key": "one", "exits": [{"key": "out", "when": [{"query": "test.ready"}]}]}]})",
          "leads 'to' a state, or is the 'end'" },
        { R"({"states": [{"key": "one", "exits": [{"key": "out", "to": "one"}]}]})", "says when it is taken" },
        { R"({"states": [{"key": "one", "exits": [{"key": "out", "to": "one", "at": {"port": "self"}, "when": []}]}]})",
          "'at' is about an 'on_event', and it has none" },
        // What cannot be told goes the way of "else", so nothing takes `next`.
        { Steps(R"({"key": "first", "if": {"query": "test.ready"}, "then": "a", "else": "b", "next": "c"},
                   {"key": "a", "wait": 1}, {"key": "b", "wait": 1}, {"key": "c", "wait": 1})"),
          "only/c: nothing leads to it" },
        { R"({"states": [{"key": "one", "holds": [{"key": "keep", "hold": "test.keep", "next": "keep"}]}]})",
          "held as long as its state" },
        { R"({"states": [{"key": "one", "holds": [{"key": "keep", "hold": "test.keep"}],
              "steps": [{"key": "begin", "on_enter": true, "next": "keep"}]}]})", "holds from its start to its end" },
        { R"({"states": [{"key": "one"}], "variables": [{"key": "v", "type": "colour"}]})", "colour" },
        { R"({"states": [{"key": "one"}], "variables": [{"key": "v", "type": "choice"}]})", "'choices' lists" },
        { R"({"states": [{"key": "one"}], "variables": [{"key": "v", "type": "number", "of": "Scene"}]})", "'of'" },
        { R"({"states": [{"key": "one"}], "slots": [{"key": "door", "most": 17}]})", "most" },
        { R"({"states": []})", "it has no states" },
    };
    for (const auto& [graph, says] : wrong)
    {
        const std::string error = Problem(graph);
        EXPECT_FALSE(error.empty()) << graph;
        EXPECT_TRUE(Says(error, says)) << graph << "\n  says: " << error;
    }
}

TEST(LogicGraphReading, EveryWayRoundWaits)
{
    const std::string back = Signal("back", "first");
    const std::pair<std::string, bool> loops[] = {
        { Signal("first", "back") + ", " + back, false },
        { R"({"key": "first", "wait": 0, "next": "back"}, )" + back, true },
        { Signal("first", "first"), false },
        // One of the ways round does not wait.
        { R"({"key": "first", "if": {"query": "test.ready"}, "then": "back", "else": "pause"},
             {"key": "pause", "wait": 1, "next": "back"}, )" + back, false },
        // All of them wait when one branch does; the first of them may not.
        { R"({"key": "first", "all_of": ["a", "b"], "next": "back"}, {"key": "a", "wait": 1}, )" + Signal("b") + ", " + back,
          true },
        { R"({"key": "first", "first_of": [{"do": "a", "then": "back"}, {"do": "b", "then": "back"}]},
             {"key": "a", "wait": 1}, )" + Signal("b") + ", " + back, false },
        { R"({"key": "first", "first_of": [{"do": "a", "then": "back"}, {"do": "b", "then": "back"}]},
             {"key": "a", "wait": 1}, {"key": "b", "wait": 2}, )" + back, true },
        // A branch that stops has ended.
        { R"({"key": "first", "all_of": ["a"], "next": "back"}, {"key": "b", "wait": 1},
             {"key": "a", "verb": "test.open", "arguments": {"target": {"port": "self"}}, "on_failure": "stop", "next": "b"}, )"
              + back,
          false },
        // What cannot be told goes where "else" does, which waits, so the branch does too.
        { R"({"key": "first", "all_of": ["a"], "next": "back"}, {"key": "pause", "wait": 1},
             {"key": "a", "if": {"query": "test.ready"}, "then": "pause", "else": "pause"}, )" + back, true },
        // The list may be empty.
        { R"({"key": "first", "for_each": "doors", "as": "one", "do": "a", "next": "back"}, {"key": "a", "wait": 1}, )" + back,
          false },
        // A loop within a branch.
        { R"({"key": "first", "for_each": "doors", "as": "one", "do": "a"}, )" + Signal("a", "b") + ", " + Signal("b", "a"),
          false },
        { R"({"key": "first", "for_each": "doors", "as": "one", "do": "a"}, {"key": "a", "wait": 1, "next": "b"}, )"
              + Signal("b", "a"),
          true },
    };
    for (const auto& [steps, waits] : loops)
    {
        const std::string error = Problem(Steps(steps));
        EXPECT_EQ(error.empty(), waits) << steps << "\n  says: " << error;
        EXPECT_TRUE(waits || Says(error, "without waiting")) << error;
    }
}

TEST(LogicGraphReading, NamesTheStepsOfALoopThatDoesNotWait)
{
    EXPECT_EQ(Problem(Steps(Signal("first", "a") + ", " + Signal("a", "b") + ", " + Signal("b", "a"))),
              "only: 'a', 'b', and back to 'a' without waiting; a loop needs a wait on the way round");
}

namespace
{
// `depth` branches one inside another, each reached by the three ways out of an "if".
std::string BranchesWithin(std::size_t depth)
{
    std::string steps;
    for (std::size_t i = 0; i < depth; ++i)
        steps += std::format(R"({{"key": "{}", "all_of": ["ask{}"]}},
                                {{"key": "ask{}", "if": {{"query": "test.ready"}}, "next": "join{}"}}, )",
                             i == 0 ? "first" : std::format("join{}", i), i, i, i + 1);
    return steps + std::format(R"({{"key": "join{}", "wait": 1}})", depth);
}

// `depth` lists worked through one inside another.
std::string ListsWithin(std::size_t depth)
{
    std::string steps;
    for (std::size_t i = 0; i < depth; ++i)
        steps += std::format(R"({{"key": "{}", "for_each": "doors", "as": "door{}", "do": "each{}"}}, )",
                             i == 0 ? "first" : std::format("each{}", i), i, i + 1);
    return steps + std::format(R"({{"key": "each{}", "wait": 1}})", depth);
}
} // namespace

TEST(LogicGraphReading, BranchesInsideBranchesAreEachLookedAtOnce)
{
    EXPECT_EQ(Problem(Steps(BranchesWithin(60))), "");
}

TEST(LogicGraphReading, SaysWhichAssetsItNeedsLoaded)
{
    LogicGraphWorld world;
    const DataAssetCompileResult read = world.Types.Find(kLogicGraphType)->Compile(*JsonParse(Steps(
        R"({"key": "first", "graph": {"data": "asset://graphs/inner.sdata"}, "next": "guard"},
           {"key": "guard", "hold": "scene.spawn_hold",
            "arguments": {"scene": {"asset": "asset://scenes/guard.sscene"}, "at": {"slot": "door"}}})")));
    ASSERT_NE(read.Value, nullptr) << read.Error;
    std::vector<std::string> needed;
    for (const AssetRef& asset : read.Dependencies)
        needed.push_back(asset.Path);
    EXPECT_EQ(needed, (std::vector<std::string>{ "asset://graphs/inner.sdata", "asset://scenes/guard.sscene" }));
}

TEST(LogicGraphMeasuring, ListsInsideListsNeverCountRoundToAFew)
{
    // Sixteen to the sixteenth is nothing at all in 64 bits.
    const std::string problem = Problem(Steps(ListsWithin(16)));
    EXPECT_TRUE(Says(problem, "1048577 flows at once; at most 64")) << problem;
    EXPECT_TRUE(Says(problem, "steps in one tick; at most 4096")) << problem;
}

TEST(LogicGraphMeasuring, CountsStepsFlowsAndTheLongestRun)
{
    struct Case
    {
        std::string Graph;
        LogicGraphMeasure Is;
    };
    const Case cases[] = {
        { States(R"({"key": "only"})"), { 0, 0, 0, false } },
        { Steps(R"({"key": "first", "end": true})"), { 2, 1, 2, true } },
        { Steps(R"({"key": "first", "wait": 1, "next": "end"}, {"key": "end", "end": true})"), { 3, 1, 3, false } },
        // It waits, and each of three branches runs.
        { Steps(R"({"key": "first", "all_of": ["a", "b", "c"]}, {"key": "a", "wait": 1}, {"key": "b", "wait": 1},
                   {"key": "c", "wait": 1})"),
          { 5, 4, 5, false } },
        // Sixteen at once, of two steps each.
        { Steps(R"({"key": "first", "for_each": "doors", "as": "one", "do": "a"}, {"key": "a", "wait": 1, "next": "b"}, )"
                + Signal("b")),
          { 4, 17, 34, false } },
        // One after another.
        { Steps(R"({"key": "first", "for_each": "doors", "as": "one", "in_turn": true, "do": "a"}, )" + Signal("a")),
          { 3, 2, 18, false } },
        // Two starts in one state, of which the most needed at once is both; a state's hold is a step and no flow.
        { R"({"states": [{"key": "only", "holds": [{"key": "keep", "hold": "test.keep",
              "arguments": {"target": {"port": "self"}}}], "steps": [{"key": "begin", "on_enter": true},
              {"key": "other", "on_signal": "Test.Red"}]}]})",
          { 3, 2, 2, false } },
        // Both starts lead to the one step, so it can run for each.
        { R"({"states": [{"key": "only", "steps": [{"key": "begin", "on_enter": true, "next": "a"},
              {"key": "other", "on_signal": "Test.Red", "next": "a"}, {"key": "a", "wait": 1}]}]})",
          { 3, 2, 4, false } },
        // It goes to a state that ends at once.
        { States(R"({"key": "one", "steps": [{"key": "begin", "on_enter": true, "next": "go"}, {"key": "go", "go_to": "two"}]},
                    {"key": "two", "steps": [{"key": "begin", "on_enter": true, "next": "end"}, {"key": "end", "end": true}]})"),
          { 4, 1, 4, true } },
    };
    for (const Case& each : cases)
    {
        const LogicGraphMeasure measure = MeasureOf(each.Graph);
        EXPECT_EQ(measure.Steps, each.Is.Steps) << each.Graph;
        EXPECT_EQ(measure.Flows, each.Is.Flows) << each.Graph;
        EXPECT_EQ(measure.LongestRun, each.Is.LongestRun) << each.Graph;
        EXPECT_EQ(measure.EndsAtOnce, each.Is.EndsAtOnce) << each.Graph;
    }
}

TEST(LogicGraphMeasuring, TakesAGraphAtEachLimitAndRefusesOnePast)
{
    const auto states = [](std::size_t count) {
        std::string text;
        for (std::size_t i = 0; i < count; ++i)
            text += std::format(R"({}{{"key": "s{}", "exits": [{{"key": "out", "when": [{{"query": "test.ready"}}], "to": "s{}"}}]}})",
                                i == 0 ? "" : ", ", i, (i + 1) % count);
        return States(text);
    };
    const auto slots = [](std::size_t count) {
        std::string text;
        for (std::size_t i = 0; i < count; ++i)
            text += std::format(R"({}{{"key": "s{}"}})", i == 0 ? "" : ", ", i);
        return std::format(R"({{"slots": [{}], "states": [{{"key": "only"}}]}})", text);
    };
    const auto variables = [](std::size_t count) {
        std::string text;
        for (std::size_t i = 0; i < count; ++i)
            text += std::format(R"({}{{"key": "v{}", "type": "number"}})", i == 0 ? "" : ", ", i);
        return std::format(R"({{"variables": [{}], "states": [{{"key": "only"}}]}})", text);
    };
    const auto exits = [](std::size_t count) {
        std::string text;
        for (std::size_t i = 0; i < count; ++i)
            text += std::format(R"({}{{"key": "e{}", "when": [{{"query": "test.ready"}}], "end": true}})",
                                i == 0 ? "" : ", ", i);
        return States(std::format(R"({{"key": "only", "exits": [{}]}})", text));
    };
    // One flow for the step that starts them.
    const auto flows = [](std::size_t count) {
        std::string names;
        std::string branches;
        for (std::size_t i = 1; i < count; ++i)
        {
            names += std::format(R"({}"b{}")", i == 1 ? "" : ", ", i);
            branches += std::format(R"(, {{"key": "b{}", "wait": 1}})", i);
        }
        return Steps(std::format(R"({{"key": "first", "all_of": [{}]}}{})", names, branches));
    };
    const auto steps = [](std::size_t count) { return Steps(Chain(count - 1)); };
    // 18, and 256 for every step inside both lists.
    const auto run = [](std::size_t inside) {
        return Steps(R"({"key": "first", "for_each": "doors", "as": "one", "in_turn": true, "do": "again"},
                        {"key": "again", "for_each": "doors", "as": "two", "in_turn": true, "do": "in"}, )"
                     + Chain(inside, "in"));
    };
    // Thirty-two flows down one chain of 127, and `alone` of one step.
    const auto shared = [](std::size_t alone) {
        std::string starts;
        for (std::size_t i = 0; i < 32 + alone; ++i)
            starts += std::format(R"({{"key": "b{}", "on_enter": true{}}}, )", i, i < 32 ? R"(, "next": "first")" : "");
        return States(std::format(R"({{"key": "only", "steps": [{}{}]}})", starts, Chain(127)));
    };
    struct Limit
    {
        std::string At;
        std::string Past;
        std::string_view Says;
    };
    const Limit limits[] = {
        { states(kMostLogicStates), states(kMostLogicStates + 1), "33 states; at most 32" },
        { slots(kMostLogicSlots), slots(kMostLogicSlots + 1), "17 slots; at most 16" },
        { variables(kMostLogicVariables), variables(kMostLogicVariables + 1), "65 variables; at most 64" },
        { exits(kMostLogicExits), exits(kMostLogicExits + 1), "257 exits; at most 256" },
        { steps(kMostLogicSteps), steps(kMostLogicSteps + 1), "257 steps; at most 256" },
        { flows(kMostLogicFlows), flows(kMostLogicFlows + 1), "65 flows at once; at most 64" },
        { run(15), run(16), "4114 steps in one tick; at most 4096" },
        { shared(0), shared(1), "4097 steps in one tick; at most 4096" },
    };
    for (const Limit& limit : limits)
    {
        EXPECT_EQ(Problem(limit.At), "");
        EXPECT_EQ(Problem(limit.Past), limit.Says);
    }
}

namespace
{
// Steps "first", "second", ... each running the inner graph.
std::string Runs(std::size_t count)
{
    std::string steps;
    for (std::size_t i = 0; i < count; ++i)
        steps += std::format(R"({}{{"key": "{}", "graph": {{"data": "{}"}}{}}})", i == 0 ? "" : ", ",
                             i == 0 ? "first" : std::format("r{}", i), kInner,
                             i + 1 < count ? std::format(R"(, "next": "r{}")", i + 1) : "");
    return Steps(steps);
}

std::string Plain(std::string_view steps)
{
    return std::format(R"({{"states": [{{"key": "only", "steps": [{{"key": "begin", "on_enter": true, "next": "first"}}, {}]}}]}})",
                       steps);
}
} // namespace

TEST(LogicGraphCompiling, TakesAsManyStepsWithTheGraphsItRunsAsTheLimitAndNoMore)
{
    LogicGraphWorld world;
    ASSERT_EQ(world.Load(kGraph, Runs(11)), "");
    ASSERT_EQ(world.Load(kInner, Plain(Chain(91))), "");
    EXPECT_EQ(world.Compile(kGraph).Measure.Steps, kMostLogicStepsUnfolded);
    ASSERT_EQ(world.Load(kInner, Plain(Chain(92))), "");
    (void)world.Compile(kGraph);
    EXPECT_TRUE(world.Reported("1035 steps with those of the graphs it runs; at most 1024"));

    // It stops short of unfolding the rest.
    ASSERT_EQ(world.Load(kInner, Plain(Chain(253))), "");
    (void)world.Compile(kGraph);
    EXPECT_TRUE(world.Reported("more than 1024 steps with those of the graphs it runs"));
}

TEST(LogicGraphCompiling, CountsTheConditionsAndValuesOfEveryGraphItRuns)
{
    const auto asks = [](std::size_t count) {
        std::string conditions;
        for (std::size_t i = 0; i < count; ++i)
            conditions += std::format(R"({}{{"query": "test.ready"}})", i == 0 ? "" : ", ");
        return Plain(std::format(R"({{"key": "first", "if": [{}]}})", conditions));
    };
    LogicGraphWorld world;
    ASSERT_EQ(world.Load(kGraph, Runs(2)), "");
    ASSERT_EQ(world.Load(kInner, asks(kMostLogicConditions / 2)), "");
    EXPECT_EQ(world.Compile(kGraph).Table.Conditions.size(), kMostLogicConditions);
    ASSERT_EQ(world.Load(kInner, asks(kMostLogicConditions / 2 + 1)), "");
    (void)world.Compile(kGraph);
    EXPECT_TRUE(world.Reported("8194 conditions, all told; at most 8192"));

    // Sixty-four variables in each of the graphs it runs, over "self" and the two slots.
    std::string variables;
    for (std::size_t i = 0; i < kMostLogicVariables; ++i)
        variables += std::format(R"({}{{"key": "v{}", "type": "number"}})", i == 0 ? "" : ", ", i);
    ASSERT_EQ(world.Load(kInner, std::format(R"({{"variables": [{}], "states": [{{"key": "only"}}]}})", variables)), "");
    ASSERT_EQ(world.Load(kGraph, Runs(63)), "");
    EXPECT_EQ(world.Compile(kGraph).Table.Values, 3u + 63u * 64u);
    ASSERT_EQ(world.Load(kGraph, Runs(64)), "");
    (void)world.Compile(kGraph);
    EXPECT_TRUE(world.Reported("4099 values, all told; at most 4096"));
}

TEST(LogicGraphCompiling, CountsTheStepsOfEveryGraphItRuns)
{
    LogicGraphWorld world;
    ASSERT_EQ(world.Load(kInner, Plain(Chain(253))), "");
    ASSERT_EQ(world.Load(kGraph, Runs(4)), "");
    EXPECT_EQ(world.Compile(kGraph).Measure.Steps, 5u + 4u * 254u);
    EXPECT_TRUE(world.Errors.empty());

    ASSERT_EQ(world.Load("asset://graphs/five.sdata", Runs(5)), "");
    (void)world.Compile("asset://graphs/five.sdata");
    EXPECT_TRUE(world.Reported("1276 steps with those of the graphs it runs; at most 1024"));
}

TEST(LogicGraphCompiling, RefusesAGraphThatRunsItselfByWhateverWay)
{
    LogicGraphWorld world;
    const auto runs = [](std::string_view path) {
        return Plain(std::format(R"({{"key": "first", "graph": {{"data": "{}"}}}})", path));
    };
    ASSERT_EQ(world.Load(kInner, runs(kGraph)), "");
    ASSERT_EQ(world.Load(kGraph, runs(kInner)), "");
    (void)world.Compile(kGraph);
    EXPECT_TRUE(world.Reported("only/first/only/first 'asset://graphs/test.sdata': the graph runs itself"))
        << world.Errors.front();
}

TEST(LogicGraphCompiling, RefusesALoopThroughAGraphThatCanEndAtOnce)
{
    const std::string around = Steps(std::format(
        R"({{"key": "first", "graph": {{"data": "{}"}}, "next": "back"}}, {})", kInner, Signal("back", "first")));
    const std::pair<std::string_view, bool> inner[] = {
        { R"({"key": "first", "end": true})", false },
        { R"({"key": "first", "wait": 1, "next": "end"}, {"key": "end", "end": true})", true },
        { R"({"key": "first", "if": {"query": "test.ready"}, "then": "end", "else": "pause"}, {"key": "pause", "wait": 1},
             {"key": "end", "end": true})", false },
    };
    for (const auto& [steps, waits] : inner)
    {
        LogicGraphWorld world;
        ASSERT_EQ(world.Load(kInner, Plain(steps)), "");
        ASSERT_EQ(world.Load(kGraph, around), "");
        (void)world.Compile(kGraph);
        EXPECT_EQ(world.Errors.empty(), waits) << steps;
        EXPECT_TRUE(waits || world.Reported("without waiting")) << steps;
    }
}

TEST(LogicGraphCompiling, AGraphIsGivenTheSlotsItNeedsAndNoOthers)
{
    const std::pair<std::string_view, std::string_view> given[] = {
        { R"({"one": {"slot": "door"}, "some": {"slot": "few"}})", "" },
        { R"({"some": {"slot": "few"}})", "slot 'one' is not given" },
        { R"({"one": {"slot": "door"}, "some": {"slot": "few"}, "more": {"slot": "door"}})", "no slot 'more'" },
        { R"({"one": {"slot": "few"}, "some": {"slot": "few"}})", "a different kind" },
        { R"({"one": {"slot": "door"}, "some": {"slot": "many"}})", "may hold 5, and this slot takes 4" },
    };
    for (const auto& [slots, says] : given)
    {
        LogicGraphWorld world;
        ASSERT_EQ(world.Load(kInner, R"({"slots": [{"key": "one"}, {"key": "some", "most": 4}, {"key": "maybe", "optional": true}],
                                        "states": [{"key": "only"}]})"), "");
        ASSERT_EQ(world.Load(kGraph, std::format(
                      R"({{"slots": [{{"key": "door"}}, {{"key": "few", "most": 4}}, {{"key": "many", "most": 5}}],
                           "states": [{{"key": "only", "steps": [{{"key": "begin", "on_enter": true, "next": "first"}},
                           {{"key": "first", "graph": {{"data": "{}"}}, "slots": {}}}]}}]}})", kInner, slots)), "");
        (void)world.Compile(kGraph);
        EXPECT_EQ(world.Errors.empty(), says.empty()) << slots;
        EXPECT_TRUE(says.empty() || world.Reported(says)) << slots;
    }
}

TEST(LogicGraphCompiling, ASlotAsksForAComponentThereIs)
{
    LogicGraphWorld world;
    ASSERT_EQ(world.Load(kInner, R"({"slots": [{"key": "door", "component": "sencha.physics.joint"}, {"key": "lamp", "component": "Lamp"}],
                                    "states": [{"key": "only"}]})"), "");
    (void)world.Compile(kInner);
    EXPECT_EQ(world.Errors, std::vector<std::string>{ "slot 'lamp': no component 'Lamp'" });
}

TEST(LogicGraphCompiling, SettingsAreFilledInForWhoeverGivesThem)
{
    LogicGraphWorld world;
    ASSERT_EQ(world.Load(kGraph, R"({"parameters": [{"key": "by", "default": 2}],
                                     "variables": [{"key": "v", "type": "number", "starts": {"param": "by"}}],
                                     "states": [{"key": "only"}]})"), "");
    const auto starts = [&](std::span<const AuthoredParameterValue> given) {
        double number = 0.0;
        (void)world.Compile(kGraph, given).Parts.at(0).Variables.at(0).Starts.Constant.TryGetNumber(number);
        return number;
    };
    EXPECT_EQ(starts({}), 2.0);
    EXPECT_EQ(starts(std::array{ AuthoredParameterValue{ .Key = "by", .Value = 7.0, .Text = {} } }), 7.0);
    (void)world.Compile(kGraph, std::array{ AuthoredParameterValue{ .Key = "bye", .Value = 7.0, .Text = {} } });
    EXPECT_TRUE(world.Reported("bye"));
}

namespace
{
// Two places at once, two more in each, and in the innermost something held and a graph run.
std::string EachWithinEach(std::string_view inner)
{
    return std::format(
        R"({{"slots": [{{"key": "gates", "most": 2}}, {{"key": "doors", "most": 3}}], "states": [{{"key": "only", "steps": [
            {{"key": "begin", "on_enter": true, "next": "first"}},
            {{"key": "first", "for_each": "gates", "as": "gate", "do": "within"}},
            {{"key": "within", "for_each": "doors", "as": "door", "do": "keep"}},
            {{"key": "keep", "hold": "test.keep", "arguments": {{"target": {{"result": "door"}}}}, "until": "rest", "next": "run"}},
            {{"key": "run", "graph": {{"data": "{}"}}, "next": "rest"}},
            {{"key": "rest", "wait": 1}} ]}}]}})",
        inner);
}
} // namespace

TEST(LogicGraphCompiling, WhatRunsAtOnceKeepsEverythingApart)
{
    LogicGraphWorld world;
    ASSERT_EQ(world.Load(kInner, R"({"variables": [{"key": "v", "type": "number"}], "states": [{"key": "only"}]})"), "");
    ASSERT_EQ(world.Load(kGraph, EachWithinEach(kInner)), "");
    const CompiledLogicGraph graph = world.Compile(kGraph);
    ASSERT_TRUE(world.Errors.empty()) << world.Errors.front();

    const CompiledLogicSteps& table = graph.Table;
    const std::uint16_t inmost = table.Steps[3].Frame;
    EXPECT_EQ(table.Frames[inmost].Instances, 6u);
    EXPECT_EQ(table.Steps[1].Frame, 0u);
    EXPECT_EQ(table.Holds, 6u);
    EXPECT_TRUE(table.Steps[5].EndsHolds);
    EXPECT_EQ(graph.Runs, 1u + 6u);
    EXPECT_EQ(graph.Parts[1].Frame, inmost);

    const std::uint16_t gate = table.Steps[1].Result;
    const std::uint16_t door = table.Steps[2].Result;
    const std::uint16_t variable = graph.Parts[1].Variables[0].Input;
    std::set<std::uint32_t> places;
    for (std::uint16_t instance = 0; instance < 6; ++instance)
    {
        places.insert(table.PlaceOf(door, inmost, instance));
        places.insert(table.PlaceOf(variable, inmost, instance));
        EXPECT_EQ(table.PlaceOf(gate, inmost, instance), table.PlaceOf(gate, inmost, 0) + instance / 3u)
            << "the three doors of one gate read the same gate";
        EXPECT_EQ(table.PlaceOf(kLogicSelfInput, inmost, instance), table.PlaceOf(kLogicSelfInput, 0, 0));
    }
    EXPECT_EQ(places.size(), 12u);
    EXPECT_LT(*places.rbegin(), table.Values);
}

TEST(LogicGraphCompiling, AListInTurnNeedsOnePlace)
{
    LogicGraphWorld world;
    ASSERT_EQ(world.Load(kGraph, Steps(R"({"key": "first", "for_each": "doors", "as": "one", "in_turn": true, "do": "rest"},
                                          {"key": "rest", "wait": 1})")), "");
    const CompiledLogicGraph graph = world.Compile(kGraph);
    ASSERT_TRUE(world.Errors.empty()) << world.Errors.front();
    EXPECT_EQ(graph.Table.Frames.size(), 1u);
    EXPECT_EQ(graph.Table.Values, graph.Table.Inputs.size());
}

TEST(LogicGraphCompiling, TextSettingsReachTheGraphsItRuns)
{
    LogicGraphWorld world;
    ASSERT_EQ(world.Load("asset://graphs/inner.sdata", R"({
        "parameters": [{ "key": "said", "type": "tag", "default_text": "Test.Red" }],
        "states": [{ "key": "only", "steps": [
            { "key": "start", "on_enter": true, "next": "count" },
            { "key": "count", "verb": "counter.set", "arguments": { "name": { "tag": { "param": "said" } }, "value": 1 } }] }] })"),
              "");
    ASSERT_EQ(world.Load(kGraph, R"({
        "parameters": [{ "key": "tag", "type": "tag" }],
        "states": [{ "key": "only", "steps": [
            { "key": "start", "on_enter": true, "next": "run" },
            { "key": "run", "graph": { "data": "asset://graphs/inner.sdata" },
              "parameters": [{ "key": "said", "text": { "param": "tag" } }] }] }] })"),
              "");
    const auto compiles = [&](std::string_view tag) {
        const AuthoredParameterValue given{ .Key = "tag", .Value = {}, .Text = std::string(tag) };
        (void)world.Compile(kGraph, std::span(&given, 1));
        return world.Errors.empty();
    };
    EXPECT_TRUE(compiles("Puzzle.Solved"));
    EXPECT_FALSE(compiles("Puzzle.Nowhere"));
    EXPECT_TRUE(world.Reported("Puzzle.Nowhere"));
}

class LogicGraphFixtures : public ::testing::Test
{
protected:
    void SetUp() override
    {
        World.Pretend(kStormMusicPath, kMusicTrackType);
        World.Pretend(kThunderPath, kCameraShakeType);
    }

    CompiledLogicGraph Compile(std::string_view path, std::string_view text)
    {
        EXPECT_EQ(World.Load(path, text), "");
        CompiledLogicGraph graph = World.Compile(path);
        for (const std::string& error : World.Errors)
            ADD_FAILURE() << error;
        for (const CompiledLogicStep& step : graph.Table.Steps)
            EXPECT_NE(step.Body, nullptr) << step.Key;
        return graph;
    }

    LogicGraphWorld World;
};

TEST_F(LogicGraphFixtures, ALockIn)
{
    const CompiledLogicGraph graph = Compile(kLockInPath, kLockIn);
    ASSERT_EQ(graph.Parts.size(), 1u);
    EXPECT_EQ(graph.Parts[0].States.size(), 3u);
    EXPECT_EQ(graph.Parts[0].Slots[1].Field.MaxElements, 4u);
    EXPECT_EQ(graph.Measure.Flows, 7u) << "itself, and one for each place";
    EXPECT_FALSE(graph.Measure.EndsAtOnce);
}

TEST_F(LogicGraphFixtures, ATimedPuzzle)
{
    const CompiledLogicGraph graph = Compile(kTimedPuzzlePath, kTimedPuzzle);
    EXPECT_EQ(graph.Measure.Flows, 3u);
    const CompiledLogicState& solved = graph.Parts[0].States[1];
    EXPECT_EQ(solved.EndStep - solved.FirstHold, 1) << "the door is held by the state itself";
    EXPECT_EQ(graph.Table.Steps[solved.FirstHold].Key, "solved/door");
}

TEST_F(LogicGraphFixtures, AStorm)
{
    const CompiledLogicGraph graph = Compile(kStormPath, kStorm);
    EXPECT_EQ(graph.Table.Choices.size(), 1u);
    EXPECT_EQ(graph.Parts[0].States[0].Exits[0].To, kNoLogicState);
}

TEST_F(LogicGraphFixtures, ALiftCalledFromTwoFloors)
{
    const CompiledLogicGraph graph = Compile(kLiftPath, kLift);
    EXPECT_EQ(graph.Parts[0].States.size(), 5u);
    EXPECT_EQ(graph.Parts[0].Start, 0u);
}

TEST_F(LogicGraphFixtures, AGraphUsedTwiceInsideAnother)
{
    ASSERT_EQ(World.Load(kWavePath, kWave), "");
    const CompiledLogicGraph graph = Compile(kTwoWavesPath, kTwoWaves);
    ASSERT_EQ(graph.Parts.size(), 3u);
    EXPECT_EQ(graph.Parts[1].States[0].Key, "waves/near/arriving");
    EXPECT_EQ(graph.Parts[2].States[0].Key, "waves/far/arriving");
    for (std::size_t part = 1; part < graph.Parts.size(); ++part)
        EXPECT_EQ(graph.Table.Steps[graph.Parts[part].RunBy].About, kWavePath);
    EXPECT_NE(graph.Parts[1].Slots[0].Input, graph.Parts[2].Slots[0].Input) << "each reads its own places";
    EXPECT_EQ(graph.Measure.Flows, 1u + 2u * (1u + 2u));
    EXPECT_EQ(graph.Measure.Steps, 5u + 2u * 6u);
}
