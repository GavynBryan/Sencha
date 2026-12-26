// The ways on from a step, read from what its kind declares: every one a step has can be led somewhere and cut
// again, and the reader finds it where the outlet wrote it.

#include "../support/LiftGraphContent.h"

#include "logic/LogicOutlets.h"

#include <core/json/JsonParser.h>
#include <core/json/JsonStringify.h>

#include <logic/graph/LogicGraphDesc.h>
#include <logic/steps/LogicStepKind.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace
{
JsonValue Read(std::string_view text)
{
    const std::optional<JsonValue> value = JsonParse(text);
    EXPECT_TRUE(value) << text;
    return value.value_or(JsonValue());
}

std::vector<std::string> KeysOf(const JsonValue& step)
{
    std::vector<std::string> keys;
    for (const LogicOutlet& outlet : LogicOutletsOf(step))
        keys.push_back(outlet.Key);
    return keys;
}

std::string LedTo(const JsonValue& step, std::string_view key)
{
    for (const LogicOutlet& outlet : LogicOutletsOf(step))
        if (outlet.Key == key)
            return outlet.To;
    return "no such outlet";
}
} // namespace

TEST(LogicOutlets, AreTheMembersThatLeadSomewhereAndThenTheStepAfter)
{
    using Keys = std::vector<std::string>;
    EXPECT_EQ(KeysOf(Read(R"({ "key": "a", "wait": 1 })")), (Keys{ "next" }));
    EXPECT_EQ(KeysOf(Read(R"({ "key": "a", "go_to": "b" })")), (Keys{}));
    EXPECT_EQ(KeysOf(Read(R"({ "key": "a", "all_of": ["b", "c"] })")), (Keys{ "all_of.0", "all_of.1", "all_of.2", "next" }))
        << "one past the last is a branch yet to be added";
    const Keys either = KeysOf(Read(R"({ "key": "a", "if": { "gone": { "slot": "x" } }, "then": "b" })"));
    EXPECT_NE(std::ranges::find(either, "then"), either.end());
    EXPECT_NE(std::ranges::find(either, "else"), either.end()) << "said or not";
    EXPECT_TRUE(KeysOf(Read(R"({ "key": "a" })")).empty()) << "no kind of step";
}

TEST(LogicOutlets, EveryOneIsLedAndCutWhereItIsRead)
{
    const JsonValue lift = Read(kLiftData);
    std::size_t tried = 0;
    for (const JsonValue& written : lift.Find("states")->AsArray()[1].Find("steps")->AsArray())
        for (const LogicOutlet& outlet : LogicOutletsOf(written))
        {
            JsonValue step = written;
            ASSERT_TRUE(LeadLogicOutlet(step, outlet.Key, "elsewhere")) << outlet.Key;
            EXPECT_EQ(LedTo(step, outlet.Key), "elsewhere") << JsonStringify(step);
            const std::size_t led = LogicOutletsOf(step).size();
            EXPECT_TRUE(LeadLogicOutlet(step, outlet.Key, {})) << outlet.Key;
            EXPECT_TRUE(LedTo(step, outlet.Key) != "elsewhere" || LogicOutletsOf(step).size() < led)
                << JsonStringify(step);
            ++tried;
        }
    EXPECT_GT(tried, 20u);
}

TEST(LogicOutlets, AreCalledWhatTheGraphCallsThem)
{
    const JsonValue lift = Read(kLiftData);
    LogicGraphDesc graph;
    std::vector<std::string> errors;
    ASSERT_TRUE(ReadLogicGraph(lift, {}, graph, errors)) << testing::PrintToString(errors);
    std::size_t compared = 0;
    for (std::size_t state = 0; state < graph.States.size(); ++state)
    {
        const JsonValue* written = lift.Find("states")->AsArray()[state].Find("steps");
        for (std::size_t step = 0; written != nullptr && step < written->Size(); ++step)
        {
            const std::vector<std::string> outlets = KeysOf(written->AsArray()[step]);
            for (const LogicExitDesc& exit : graph.States[state].Steps[step].Exits)
            {
                const bool ends = graph.States[state].Steps[step].Kind->Part == LogicStepPart::Finish;
                EXPECT_TRUE(ends || std::ranges::find(outlets, exit.Name) != outlets.end())
                    << exit.Name << " of " << JsonStringify(written->AsArray()[step]);
                compared += ends ? 0 : 1;
            }
        }
    }
    EXPECT_GT(compared, 20u);
}

TEST(LogicOutlets, ABranchLedNowhereGoes)
{
    JsonValue step = Read(R"({ "key": "a", "all_of": ["b", "c"] })");
    ASSERT_TRUE(LeadLogicOutlet(step, "all_of.0", {}));
    EXPECT_EQ(JsonStringify(*step.Find("all_of")), R"(["c"])");
    ASSERT_TRUE(LeadLogicOutlet(step, "all_of.1", "d"));
    EXPECT_EQ(JsonStringify(*step.Find("all_of")), R"(["c","d"])");
    EXPECT_FALSE(LeadLogicOutlet(step, "all_of.2", {})) << "there is none there to cut";
    EXPECT_FALSE(LeadLogicOutlet(step, "then", "d")) << "a join has no such way on";
}

TEST(LogicOutlets, ARefusalHasOneForEachReasonWrittenAndOneForTheRest)
{
    JsonValue step = Read(R"({ "key": "a", "verb": "joint.unlock", "on_refused": { "full": "b" } })");
    EXPECT_EQ(LedTo(step, "on_refused.full"), "b");
    EXPECT_EQ(LedTo(step, "on_refused.*"), "");
    ASSERT_TRUE(LeadLogicOutlet(step, "on_refused.*", "c"));
    ASSERT_TRUE(LeadLogicOutlet(step, "on_refused.full", {}));
    EXPECT_EQ(JsonStringify(*step.Find("on_refused")), R"({"*":"c"})");
    ASSERT_TRUE(LeadLogicOutlet(step, "on_refused.*", {}));
    EXPECT_EQ(step.Find("on_refused"), nullptr);
}
