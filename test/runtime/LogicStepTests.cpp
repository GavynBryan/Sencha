#include "LogicGraphWorld.h"

#include <authored/AuthoredPhrase.h>
#include <logic/graph/LogicGraphDesc.h>
#include <logic/steps/LogicSignal.h>
#include <logic/steps/LogicStepKind.h>
#include <logic/steps/LogicStepResults.h>
#include <logic/steps/LogicStepWires.h>

#include <format>
#include <map>
#include <set>

// Each kind of step on its own: what it does, which way it goes, and what is said of one written wrong.

namespace
{
constexpr std::string_view kGraph = "asset://graphs/test.sdata";

// One state that starts at step "begin", in a graph with a variable, a slot and a list.
std::string OneState(std::string_view steps)
{
    return std::format(R"({{
        "slots": [{{"key": "door"}}, {{"key": "doors", "most": 4}}],
        "variables": [{{"key": "took", "type": "number", "starts": 0}}],
        "states": [
            {{"key": "only", "exits": [{{"key": "out", "when": [{{"query": "test.ready"}}], "to": "after"}}], "steps": [
                {{"key": "begin", "on_enter": true, "next": "first"}},
                {} ]}},
            {{"key": "after"}} ] }})",
                       steps);
}

std::string SetTook(std::string_view key, int number)
{
    return std::format(R"({{"key": "{}", "set": "took", "to": {}}})", key, number);
}

class LogicStepFlow : public ::testing::Test
{
protected:
    void Compile(std::string_view steps)
    {
        ASSERT_EQ(World.Load(kGraph, OneState(steps)), "");
        Graph = World.Compile(kGraph);
        ASSERT_TRUE(World.Errors.empty()) << World.Errors.front();
        Self = World.Entities.CreateEntity();
        Door = World.Entities.CreateEntity();
        Source.Instigator = World.Entities.CreateEntity();
        Memory.Values.assign(Graph.Table.Values, {});
        Memory.Values[kLogicSelfInput] = AuthoredValue::Entity(Self);
        Memory.Values[Graph.Parts[0].Slots[0].Input] = AuthoredValue::Entity(Door);
        Choices.Places.assign(Graph.Table.Choices.size(), {});
    }

    LogicFlowOutcome Run()
    {
        LogicStepRun run{ .Table = Graph.Table,
                          .Evaluator = Evaluator,
                          .Read = { .Entities = World.Entities, .Queries = &*World.Queries, .Tags = &World.Tags,
                                    .Inputs = Memory },
                          .Memory = Memory,
                          .Verbs = *World.Verbs,
                          .Events = &*World.Events,
                          .Source = Source,
                          .Choices = &Choices };
        return RunLogicFlow(Graph.Table.Steps[0].Exits[0], run);
    }

    // What the variable is after one run.
    double Took()
    {
        AuthoredValue& took = Memory.Values[Graph.Parts[0].Variables[0].Input];
        took = AuthoredValue::Float(0.0);
        (void)Run();
        double number = -1.0;
        (void)took.TryGetNumber(number);
        return number;
    }

    std::string StepAt(const LogicFlowOutcome& outcome) const { return Graph.Table.Steps[outcome.Step].Key; }

    LogicGraphWorld World;
    CompiledLogicGraph Graph;
    AuthoredEvaluator Evaluator;
    LogicStepValues Memory;
    LogicChoices Choices;
    VerbInvocationSource Source;
    EntityId Self;
    EntityId Door;
};

struct HeardEvents
{
    std::vector<AuthoredOccurrence> Heard;

    void Take(AuthoredAnnouncement& announcement, AuthoredEventReceipt&)
    {
        if (const HeldOccurrence held = announcement.Hold())
            Heard.push_back(*held);
    }
};
} // namespace

TEST(LogicStepKind, IsToldByOneMemberThatNoOtherKindHas)
{
    std::set<std::string_view> named;
    for (const LogicStepKind* kind : LogicStepKinds())
    {
        EXPECT_TRUE(named.insert(kind->What.Name).second) << kind->What.Name;
        EXPECT_FALSE(kind->What.Label.empty() || kind->What.Summary.empty()) << kind->What.Name;
        EXPECT_NE(kind->Read, nullptr) << kind->What.Name;
        EXPECT_NE(kind->Compile, nullptr) << kind->What.Name;
    }
    for (const LogicStepKind* kind : LogicStepKinds())
        for (const std::string_view member : LogicMemberNames(kind->Members))
            EXPECT_FALSE(named.contains(member)) << kind->What.Name << " has " << member;
}

TEST(LogicStepKind, EachSaysItselfInAPhraseOverItsOwnMembers)
{
    const auto check = [](std::string_view phrase, std::vector<AuthoredPhraseName> names,
                          std::span<const LogicStepMember> members, std::string_view what) {
        for (const LogicStepMember& member : members)
            names.push_back({ .Name = std::string(member.Name), .MayBeAbsent = !member.Needed });
        std::vector<std::string> errors;
        ValidateAuthoredPhrase(phrase, names, what, errors);
        EXPECT_FALSE(phrase.empty()) << what;
        EXPECT_TRUE(errors.empty()) << errors.front();
    };
    for (const LogicStepKind* kind : LogicStepKinds())
        check(kind->Phrase, { { .Name = std::string(kind->What.Name) } }, kind->Members, kind->What.Name);
    for (const std::string_view exit : { R"({ "on_event": "test.rang" })", R"({ "when": [] })" })
    {
        const JsonValue written = *JsonParse(exit);
        check(LogicStateExitPhrase(written), { { .Name = written.AsObject().front().first } }, LogicStateExitMembers(),
              exit);
    }
}

TEST(LogicStepKind, OneThatRunsInAResponseNeverNeedsItsFlowKept)
{
    for (const LogicStepKind* kind : LogicStepKinds())
    {
        const bool runsWhole = kind->Part == LogicStepPart::Act && kind->Run != nullptr;
        EXPECT_TRUE(runsWhole || !kind->InCommands) << kind->What.Name;
    }
}

TEST_F(LogicStepFlow, AVerbGoesTheWayItHasForTheReasonItRefused)
{
    Compile(R"({"key": "first", "verb": "test.open", "arguments": {"target": {"slot": "door"}},
                "on_refused": {"busy": "busy", "*": "other"}, "next": "opened"},)"
            + SetTook("opened", 1) + "," + SetTook("busy", 2) + "," + SetTook("other", 3));

    const std::pair<VerbAnswer, double> ways[] = {
        { {}, 1.0 },
        { VerbAnswerOf(TestOpenRefusal::Busy), 2.0 },
        { VerbAnswerOf(TestOpenRefusal::Locked), 3.0 },
        { VerbAdmission::Unavailable, 3.0 },
    };
    for (const auto& [answer, way] : ways)
    {
        World.Doors.Answer = answer;
        EXPECT_EQ(Took(), way);
    }
    ASSERT_EQ(World.Doors.Opened.size(), 1u);
    EXPECT_EQ(World.Doors.Opened[0].Target, Door);
}

TEST_F(LogicStepFlow, AVerbThatFailsWithNoWayForItGoesOnOrStops)
{
    World.Doors.Answer = VerbAnswerOf(TestOpenRefusal::Locked);
    const std::string open = R"({"key": "first", "verb": "test.open", "arguments": {"target": {"slot": "door"}},
                                "on_refused": {"busy": "after"}, "next": "after")";
    Compile(open + "}," + SetTook("after", 1));
    EXPECT_EQ(Took(), 1.0);
    EXPECT_FALSE(Run().Stopped);

    Compile(open + R"(, "on_failure": "stop"},)" + SetTook("after", 1));
    EXPECT_EQ(Took(), 0.0);
    const LogicFlowOutcome outcome = Run();
    EXPECT_TRUE(outcome.Stopped);
    EXPECT_EQ(outcome.Failed, 1u);
    EXPECT_EQ(outcome.FirstFailure.Detail, static_cast<std::uint16_t>(TestOpenRefusal::Locked));
    EXPECT_EQ(Graph.Table.Steps[outcome.FirstFailedStep].Key, "only/first");

    // A way of its own is taken even where the rest stop it.
    World.Doors.Answer = VerbAnswerOf(TestOpenRefusal::Busy);
    EXPECT_EQ(Took(), 1.0);
}

TEST_F(LogicStepFlow, AStepReadsWhatAnEarlierOneAnswered)
{
    Compile(R"({"key": "first", "verb": "test.open", "arguments": {"target": {"slot": "door"}}, "as": "it", "next": "again"},
               {"key": "again", "verb": "test.open", "arguments": {"target": {"result": "it"}, "amount": 4}})");
    EXPECT_EQ(Run().Done, 2u);
    ASSERT_EQ(World.Doors.Opened.size(), 2u);
    EXPECT_EQ(World.Doors.Opened[1].Target, Door);
    EXPECT_EQ(World.Doors.Opened[1].Amount, 4.0);
}

TEST_F(LogicStepFlow, AnIfGoesOneWayWhenItHoldsAnotherWhenItDoesNotAndAThirdWhenItCannotTell)
{
    const std::string ways = SetTook("yes", 1) + "," + SetTook("no", 2);
    const std::string asks = R"({"key": "first", "if": {"query": "test.ready"}, "then": "yes", "else": "no")";

    Compile(asks + R"(, "unknown": "ask_later"},)" + SetTook("ask_later", 3) + "," + ways);
    EXPECT_EQ(Took(), 1.0);
    World.Doors.Ready = false;
    EXPECT_EQ(Took(), 2.0);
    World.Doors.Known = AuthoredQueryStatus::NotYetKnown;
    EXPECT_EQ(Took(), 3.0);

    Compile(asks + "}," + ways);
    EXPECT_EQ(Took(), 2.0) << "what cannot be told goes the way of no, when it has none of its own";
}

TEST(LogicChoices, SeedsNextToEachOtherDoNotDrawTheSameNumbersOneDrawApart)
{
    LogicChoices one;
    LogicChoices next;
    one.Seed = 7;
    next.Seed = 8;
    (void)one.Draw();
    EXPECT_NE(one.Draw(), next.Draw());
}

TEST_F(LogicStepFlow, AnIfWithNoWayForItsAnswerGoesToNext)
{
    Compile(R"({"key": "first", "if": [{"query": "test.ready"}], "then": "yes", "next": "either"},)"
            + SetTook("yes", 1) + "," + SetTook("either", 2));
    EXPECT_EQ(Took(), 1.0);
    World.Doors.Ready = false;
    EXPECT_EQ(Took(), 2.0);
}

class LogicChooseStep : public LogicStepFlow
{
protected:
    void CompileOrder(std::string_view order, std::string_view first = R"({"do": "a"})")
    {
        Compile(std::format(R"({{"key": "first", "choose": "{}", "none": "none",
                                "options": [{}, {{"do": "b"}}, {{"do": "c"}}]}},)", order, first)
                + SetTook("a", 1) + "," + SetTook("b", 2) + "," + SetTook("c", 3) + "," + SetTook("none", 4));
    }

    std::vector<double> Take(int times)
    {
        std::vector<double> taken;
        for (int i = 0; i < times; ++i)
            taken.push_back(Took());
        return taken;
    }
};

TEST_F(LogicChooseStep, TakesTheFirstThatMayBeTaken)
{
    CompileOrder("first", R"({"when": [{"query": "test.ready"}], "do": "a"})");
    EXPECT_EQ(Take(2), (std::vector<double>{ 1, 1 }));
    World.Doors.Ready = false;
    EXPECT_EQ(Take(2), (std::vector<double>{ 2, 2 }));
}

TEST_F(LogicChooseStep, TakesEachInTurnAndPassesOverOneThatMayNotBe)
{
    CompileOrder("in_order", R"({"when": [{"query": "test.ready"}], "do": "a"})");
    EXPECT_EQ(Take(4), (std::vector<double>{ 1, 2, 3, 1 }));
    World.Doors.Ready = false;
    EXPECT_EQ(Take(3), (std::vector<double>{ 2, 3, 2 }));
}

TEST_F(LogicChooseStep, ShufflesSoEachComesOnceBeforeAnyComesAgain)
{
    CompileOrder("shuffled");
    std::set<std::vector<double>> orders;
    for (std::uint64_t seed = 0; seed < 32; ++seed)
    {
        Choices.Seed = seed;
        const std::vector<double> round = Take(3);
        EXPECT_EQ(std::set<double>(round.begin(), round.end()).size(), 3u);
        orders.insert(round);
    }
    EXPECT_EQ(orders.size(), 6u);
}

TEST_F(LogicChooseStep, DrawsByWeightAndTheSameForTheSameSeed)
{
    CompileOrder("random", R"({"do": "a", "weight": 6})");
    std::map<double, int> counts;
    for (const double taken : Take(4000))
        ++counts[taken];
    EXPECT_NEAR(counts[1], 3000, 150);
    EXPECT_NEAR(counts[2], 500, 100);
    EXPECT_NEAR(counts[3], 500, 100);

    Choices.Drawn = 0;
    const std::vector<double> once = Take(20);
    Choices.Drawn = 0;
    EXPECT_EQ(Take(20), once);
}

TEST_F(LogicChooseStep, GoesTheWayOfNoneWhenNothingMayBeTaken)
{
    World.Doors.Ready = false;
    Compile(R"({"key": "first", "choose": "random", "none": "none",
                "options": [{"when": [{"query": "test.ready"}], "do": "a"}]},)"
            + SetTook("a", 1) + "," + SetTook("none", 4));
    EXPECT_EQ(Took(), 4.0);
}

TEST_F(LogicStepFlow, SettingFromWhatHasNoValueLeavesTheVariableAsItWas)
{
    Compile(R"({"key": "first", "set": "took", "to": 5, "next": "again"},
               {"key": "again", "set": "took", "to": {"query": "joint.position", "arguments": {"joint": {"slot": "door"}}}})");
    EXPECT_EQ(Took(), 5.0);
    const LogicFlowOutcome outcome = Run();
    EXPECT_EQ(outcome.Failed, 1u);
    EXPECT_EQ(outcome.FirstFailure.Status, VerbAdmission::InvalidArguments);
}

TEST_F(LogicStepFlow, AnnouncesAtAnEntityWithWhoeverCausedItAsInstigator)
{
    HeardEvents heard;
    const AuthoredEventReceiverToken hearing = World.Events->Receive<&HeardEvents::Take>(heard);
    Compile(R"({"key": "first", "announce": "sensor.enter", "at": {"slot": "door"}, "next": "signal"},
               {"key": "signal", "signal": "Lift.Stop", "at": {"slot": "door"}, "next": "own"},
               {"key": "own", "announce": "sensor.enter", "with": {"activator": {"slot": "door"}}})");
    EXPECT_EQ(Run().Done, 3u);

    ASSERT_EQ(heard.Heard.size(), 3u);
    EntityId entity;
    EXPECT_EQ(heard.Heard[0].At.Source, Door);
    EXPECT_TRUE(heard.Heard[0].Payload.TryGetEntity(0, entity) && entity == Source.Instigator);
    GameplayTagId signal;
    EXPECT_EQ(heard.Heard[1].At.Source, Door);
    EXPECT_TRUE(heard.Heard[1].Payload.TryGetTag(0, signal) && signal == World.Tags.FindTag("Lift.Stop"));
    EXPECT_TRUE(heard.Heard[1].Payload.TryGetEntity(1, entity) && entity == Source.Instigator);
    EXPECT_EQ(heard.Heard[2].At.Source, Self);
    EXPECT_TRUE(heard.Heard[2].Payload.TryGetEntity(0, entity) && entity == Door);
}

TEST_F(LogicStepFlow, StopsAtAStepThatNeedsItsFlowKeptAndSaysWhereItGoes)
{
    Compile(R"({"key": "first", "set": "took", "to": 1, "next": "pause"}, {"key": "pause", "wait": 2})");
    LogicFlowOutcome outcome = Run();
    EXPECT_EQ(outcome.End, LogicFlowEnd::NeedsKeeping);
    EXPECT_EQ(StepAt(outcome), "only/pause");

    Compile(R"({"key": "first", "go_to": "after"})");
    outcome = Run();
    EXPECT_EQ(outcome.End, LogicFlowEnd::GoesToState);
    EXPECT_EQ(Graph.Parts[0].States[outcome.State].Key, "after");

    Compile(R"({"key": "first", "end": true})");
    EXPECT_EQ(Run().End, LogicFlowEnd::EndsGraph);
}

TEST(LogicStepReading, SaysWhatIsWrongWithAStep)
{
    const std::pair<std::string_view, std::string_view> wrong[] = {
        { R"({"key": "first"})", "says what it does with one of 'on_enter'" },
        { R"({"key": "first", "wait": 1, "end": true})", "'end'" },
        { R"({"key": "first", "wait": 1, "nxt": "first"})", "nxt" },
        { R"({"key": "first", "wait": 1, "next": 3})", "'next' names the step it leads to" },
        { R"({"key": "first", "wait": {"between": [1]}})", "'between' is the shortest and the longest time" },
        { R"({"key": "first", "wait": {"between": [9, 2]}})", "'between' gives the shortest time first" },
        { R"({"key": "first", "end": true, "next": "first"})", "the flow ends at it, so it has no 'next'" },
        { R"({"key": "first", "wait_for": "sensor.enter", "with": 3})", "'with' is an object" },
        { R"({"key": "first", "wait_until": []})", "'wait_until' lists what must be true" },
        { R"({"key": "first", "choose": "last", "options": [{}]})", "'choose' is \"first\"" },
        { R"({"key": "first", "choose": "random", "options": []})", "'options' is a list" },
        { R"({"key": "first", "choose": "random", "options": [{"weight": 0}]})", "'weight' is a number above zero" },
        { R"({"key": "first", "set": "took"})", "'to' is needed" },
        { R"({"key": "first", "signal": "Lift.Stop"})", "'at' is needed" },
        { R"({"key": "first", "for_each": "doors", "do": "first"})", "'as'" },
        { R"({"key": "first", "for_each": "doors", "as": "one"})", "'do' is needed" },
        { R"({"key": "first", "first_of": [{"then": "first"}]})", "a branch is {do, then}" },
        { R"({"key": "first", "all_of": []})", "'all_of' lists the steps it starts" },
        { R"({"key": "first", "verb": "test.open", "on_failure": "halt"})", "'on_failure' is" },
        { R"({"key": "first", "hold": "test.keep", "until": "first"})", "'until' names another step" },
        { R"({"key": "first", "verb": "test.open", "on_refused": "first"})", "'on_refused' says what to do" },
        { R"({"key": "first", "wait_for": "sensor.enter", "at": {"slot": "door"}, "anywhere": true})", "not both" },
        { R"({"key": "first", "graph": {"asset": "asset://a.smesh"}})", "'graph' is {data}, a logic graph" },
        { R"({"key": "first", "end": false})", "'end' is true" },
    };
    LogicGraphWorld world;
    for (const auto& [step, says] : wrong)
    {
        const std::string error = world.Load(kGraph, OneState(step));
        EXPECT_TRUE(Says(error, says)) << step << "\n  says: " << error;
    }
}

TEST(LogicStepReading, ChoosesAmongAsManyOptionsAsTheLimitAndNoMore)
{
    const auto choose = [](std::size_t count) {
        std::string options;
        for (std::size_t i = 0; i < count; ++i)
            options += i == 0 ? "{}" : ", {}";
        return OneState(std::format(R"({{"key": "first", "choose": "random", "options": [{}]}})", options));
    };
    LogicGraphWorld world;
    EXPECT_EQ(world.Load(kGraph, choose(32)), "");
    EXPECT_TRUE(Says(world.Load(kGraph, choose(33)), "chooses among at most 32 options"));
}

TEST(LogicStepCompiling, SaysWhatIsWrongWithAStep)
{
    const std::pair<std::string_view, std::string_view> wrong[] = {
        { R"({"key": "first", "verb": "test.shut"})", "test.shut" },
        { R"({"key": "first", "verb": "test.keep", "arguments": {"target": {"slot": "door"}}})", "is a lease" },
        { R"({"key": "first", "hold": "test.open", "arguments": {"target": {"slot": "door"}}})", "test.open" },
        { R"({"key": "first", "verb": "test.open", "arguments": {"target": {"slot": "gate"}}})", "gate" },
        { R"({"key": "first", "verb": "test.open", "arguments": {"target": {"slot": "doors"}}})", "a different kind" },
        { R"({"key": "first", "verb": "test.open", "arguments": {"target": {"slot": "door"}},
              "on_refused": {"asleep": "end"}}, {"key": "end", "end": true})", "'asleep' is not a reason it refuses for" },
        { R"({"key": "first", "set": "taken", "to": 1})", "taken" },
        { R"({"key": "first", "set": "took", "to": {"slot": "door"}})", "a different kind" },
        { R"({"key": "first", "set": "took", "to": 1, "next": "open"},
             {"key": "open", "verb": "test.open", "arguments": {"target": {"result": "it"}}, "as": "it"})",
          "no earlier step names a result 'it'" },
        { R"({"key": "first", "wait_for": "sensor.entre"})", "no event 'sensor.entre'" },
        { R"({"key": "first", "wait_for": "sensor.enter", "with": {"who": {"slot": "door"}}})", "no field 'who'" },
        { R"({"key": "first", "wait_for": "sensor.enter", "as": "it", "at": {"result": "it", "member": "activator"}})",
          "no earlier step names a result 'it'" },
        { R"({"key": "first", "wait_for": "sensor.enter", "as": "it",
              "with": {"activator": {"result": "it", "member": "activator"}}})",
          "no earlier step names a result 'it'" },
        { R"({"key": "first", "wait_for": "projectile.hit", "with": {"point": {"slot": "door"}}})",
          "cannot be compared" },
        { R"({"key": "first", "for_each": "door", "as": "one", "do": "each"}, {"key": "each", "wait": 1})",
          "a list slot holds several" },
        { R"({"key": "first", "wait_hold": "first"})", "is not something held" },
        { R"({"key": "first", "for_each": "doors", "as": "one", "in_turn": false, "do": "keep", "next": "gone"},
             {"key": "keep", "hold": "test.keep", "arguments": {"target": {"result": "one"}}},
             {"key": "gone", "wait_hold": "keep"})", "is held once for each entity of a list" },
        { R"({"key": "first", "graph": {"data": "asset://graphs/none.sdata"}})", "is not a logic graph that is loaded" },
    };
    for (const auto& [step, says] : wrong)
    {
        LogicGraphWorld world;
        ASSERT_EQ(world.Load(kGraph, OneState(step)), "") << step;
        (void)world.Compile(kGraph);
        EXPECT_TRUE(world.Reported(says)) << step << "\n  says: "
                                          << (world.Errors.empty() ? "nothing" : world.Errors.front());
    }
}

TEST(LogicStepCompiling, TheEntityAListIsAtIsReadOnlyByTheStepsStartedForIt)
{
    const auto step = [](std::string_view key, std::string_view next) {
        return std::format(R"({{"key": "{}", "verb": "test.open", "arguments": {{"target": {{"result": "one"}}}}{}}})", key,
                           next);
    };
    const std::string each = R"({"key": "first", "for_each": "doors", "as": "one", "do": "inside")";
    LogicGraphWorld world;
    ASSERT_EQ(world.Load(kGraph, OneState(each + "}, " + step("inside", ""))), "");
    (void)world.Compile(kGraph);
    EXPECT_TRUE(world.Errors.empty());

    LogicGraphWorld after;
    ASSERT_EQ(after.Load(kGraph, OneState(each + R"(, "next": "outside"}, )" + step("inside", "") + ", " + step("outside", ""))), "");
    (void)after.Compile(kGraph);
    EXPECT_TRUE(after.Reported("only/outside"));
    EXPECT_FALSE(after.Reported("only/inside"));
}

TEST(LogicStepResults, AnAnswerIsReadOnlyWhereTheWiresLeadFromTheStepThatGaveIt)
{
    LogicGraphWorld world;
    ASSERT_EQ(world.Load(kGraph, OneState(R"(
        {"key": "first", "verb": "test.open", "arguments": {"target": {"slot": "door"}}, "as": "it", "next": "each"},
        {"key": "each", "for_each": "doors", "as": "one", "do": "inside", "next": "last"},
        {"key": "inside", "wait": 1},
        {"key": "last", "wait": 1})")), "");
    const std::shared_ptr<const LogicGraphAsset> asset =
        world.Data.TryGetShared<LogicGraphAsset>(world.Data.Find(kGraph), kLogicGraphType);
    ASSERT_NE(asset, nullptr);
    const std::vector<LogicStepDesc>& steps = asset->Graph->States[0].Steps;
    const LogicStepEnvironment environment = LogicStepEnvironmentOf(world.Entities, nullptr, &world.Data);
    const auto readableAt = [&](std::string_view key) {
        std::set<std::string> names;
        const LogicStepBlock block{ .Steps = steps, .Names = {}, .States = {}, .Path = {} };
        for (const AuthoredName& name : NamesReadableAtStep(block, environment, FindLogicStep(steps, key).value()))
            names.insert(name.Name);
        return names;
    };
    EXPECT_EQ(readableAt("first"), std::set<std::string>{}) << "a verb cannot read its own answer";
    EXPECT_EQ(readableAt("inside"), (std::set<std::string>{ "it", "one" }));
    EXPECT_EQ(readableAt("last"), std::set<std::string>{ "it" }) << "the list is worked through by then";
}
