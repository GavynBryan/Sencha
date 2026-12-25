// A graph edited as a sheet, through the same document, properties and undo as any other data: every row
// is one the graph's own words lay out, and an edit that would break what names something carries it along.

#include "../support/LooseContent.h"

#include "data/DataDocumentSet.h"
#include "data/DataProperties.h"
#include "data/DataSubtypeAuthoring.h"
#include "documents/DocumentSourceSet.h"
#include "logic/LogicGraphAuthoring.h"
#include "properties/PropertyTree.h"
#include "vocabulary/ProjectVocabulary.h"

#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetRegistry.h>
#include <core/json/JsonStringify.h>
#include <logic/graph/LogicGraphDesc.h>
#include <logic/steps/LogicStepKind.h>
#include <world/serialization/ComponentSerializerRegistry.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace
{
constexpr std::string_view kLift = "asset://graphs/lift.sdata";
constexpr std::string_view kExpress = "asset://graphs/express.sdata";

// One of every kind of step, and something that names each thing there is to name.
constexpr std::string_view kLiftData = R"({
  "parameters": [{ "key": "settle", "default": 1.5 }],
  "slots": [{ "key": "car" }, { "key": "doors", "most": 4 }, { "key": "button" }],
  "variables": [{ "key": "trips", "type": "integer", "starts": 0 }, { "key": "caller", "type": "entity" }],
  "start": "resting",
  "states": [
    { "key": "resting",
      "exits": [{ "key": "called", "on_event": "sensor.enter", "at": { "slot": "button" }, "to": "moving" }] },
    { "key": "moving",
      "holds": [{ "key": "shut", "hold": "joint.motor_hold", "arguments": { "joint": { "slot": "car" }, "mode": "position", "target": 0.0 } }],
      "exits": [{ "key": "lost", "when": { "gone": { "slot": "car" } }, "end": true }],
      "steps": [
        { "key": "start", "on_enter": true, "next": "count" },
        { "key": "count", "set": "trips", "to": 1, "next": "settle" },
        { "key": "settle", "wait": { "param": "settle" }, "next": "each" },
        { "key": "each", "for_each": { "slot": "doors" }, "as": "door", "do": "open", "next": "branch" },
        { "key": "open", "hold": "joint.motor_hold", "arguments": { "joint": { "result": "door" }, "mode": "position", "target": 1.0 }, "until": "arrive" },
        { "key": "branch", "if": { "value": { "variable": "trips" }, "greater": 3 }, "then": "arrive", "else": "pick" },
        { "key": "pick", "choose": "random", "options": [{ "then": "both" }, { "then": "race" }], "none": "both" },
        { "key": "both", "all_of": ["pause", "pause_too"], "next": "arrive" },
        { "key": "pause", "wait": 1.0 },
        { "key": "pause_too", "wait_until": { "gone": { "slot": "button" } } },
        { "key": "race", "first_of": [{ "do": "listen" }, { "do": "timeout" }], "next": "arrive" },
        { "key": "listen", "wait_for": "sensor.enter", "at": { "slot": "button" }, "as": "heard" },
        { "key": "timeout", "wait": { "between": [2, 9] } },
        { "key": "arrive", "go_to": "resting" },
        { "key": "pressed", "on_event": "sensor.enter", "at": { "slot": "button" }, "as": "press", "next": "remember" },
        { "key": "remember", "set": "caller", "to": { "result": "press", "member": "activator" }, "next": "tell" },
        { "key": "tell", "signal": "Lift.Called", "at": { "slot": "car" }, "next": "leave" },
        { "key": "leave", "end": true } ] } ]
})";

std::string DocumentOf(std::string_view data)
{
    return std::format(R"({{ "type": "logic.graph", "version": 1, "data": {} }})", data);
}

class LogicGraphSheetTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        std::filesystem::create_directories(Root / "graphs");
        std::ofstream(Root / "graphs/lift.sdata") << DocumentOf(kLiftData);
        std::ofstream(Root / "graphs/words.sdata")
            << R"({ "type": "gameplay.tag_declarations", "version": 1, "data": { "tags": ["Lift.Called"] } })";
        (void)ScanAssetsDirectory(Root.generic_string(), Assets.Registry, Assets.Assets.Kinds());
        Set = std::make_unique<DataDocumentSet>(Store, DataDocumentSetConfig{ .ContentRoot = Root, .Subtypes = {} });
        Authoring.Register(CreateLogicGraphAuthoring(Assets, Store, Vocabulary));
        Properties = std::make_unique<DataProperties>(*Set, [this] { return Set->Active(); }, &Authoring);
        Lift = &Open(kLift);
    }

    void TearDown() override
    {
        Sources.DiscardAll();
        Properties.reset();
        Set.reset();
        std::error_code ignored;
        std::filesystem::remove_all(Root, ignored);
    }

    DataDocument& Open(std::string_view path)
    {
        std::string error;
        DataDocument* document = Set->OpenOrFocus(path, error);
        EXPECT_NE(document, nullptr) << error;
        return *document;
    }

    // Every row, however deep.
    std::vector<PropertyNode> All()
    {
        std::vector<PropertyNode> all;
        const std::function<void(const std::vector<PropertyNode>&)> walk = [&](const std::vector<PropertyNode>& nodes) {
            for (const PropertyNode& node : nodes)
            {
                all.push_back(node);
                walk(node.Children);
            }
        };
        walk(Properties->Nodes());
        return all;
    }

    PropertyNode Row(std::string_view key)
    {
        const std::vector<PropertyNode> nodes = Properties->Nodes();
        const PropertyNode* found = FindProperty(nodes, key);
        EXPECT_NE(found, nullptr) << key;
        return found != nullptr ? *found : PropertyNode{};
    }

    PropertyEditResult Give(std::string_view key, std::string_view value)
    {
        return Properties->BeginEdit(key) ? Properties->CommitEdit(key, value) : PropertyEditResult::Refused;
    }

    std::vector<std::string> Problems()
    {
        std::vector<std::string> problems;
        for (const PropertyNode& node : All())
            if (node.Key.find("!graph") != std::string::npos)
                problems.push_back(node.Value + node.Reading);
        return problems;
    }

    const JsonValue& State(std::size_t index) { return Lift->WholeData()->Find("states")->AsArray()[index]; }
    std::string Said(const JsonValue& value) { return JsonStringify(value); }
    const JsonValue& Step(std::string_view key)
    {
        for (const JsonValue& step : State(1).Find("steps")->AsArray())
            if (step.Find("key")->AsString() == key)
                return step;
        ADD_FAILURE() << "no step " << key;
        return State(1);
    }
    std::string KeyOfStep(std::string_view key)
    {
        const JsonValue::Array& steps = State(1).Find("steps")->AsArray();
        const auto at = std::ranges::find_if(steps, [&](const JsonValue& step) { return step.Find("key")->AsString() == key; });
        return std::format("$.data.states[1].steps[{}]", at - steps.begin());
    }

    std::filesystem::path Root = std::filesystem::temp_directory_path()
        / std::format("sencha_graph_sheet_{}", std::random_device{}());
    LoggingProvider Logging;
    ComponentSerializerRegistry Serializers;
    RuntimeAssets Assets{ Logging, Serializers };
    DocumentSourceSet Sources;
    DataDocumentStore Store{ Assets, Sources };
    ProjectVocabulary Vocabulary{ Assets, {} };
    DataSubtypeAuthoringRegistry Authoring;
    std::unique_ptr<DataDocumentSet> Set;
    std::unique_ptr<DataProperties> Properties;
    DataDocument* Lift = nullptr;
};
} // namespace

TEST_F(LogicGraphSheetTest, TheGraphItTestsHasOneOfEveryKindOfStep)
{
    std::set<const LogicStepKind*> seen;
    for (std::size_t state = 0; state < 2; ++state)
        for (const std::string_view list : { "steps", "holds" })
            if (const JsonValue* steps = State(state).Find(list))
                for (const JsonValue& step : steps->AsArray())
                    seen.insert(LogicStepKindOf(step));
    // These need more than one file holds: a verb with nothing to do it, an event nobody raises, another graph.
    const std::set<std::string_view> elsewhere{ "verb", "announce", "graph", "wait_hold", "on_signal" };
    for (const LogicStepKind* kind : LogicStepKinds())
        EXPECT_TRUE(seen.contains(kind) || elsewhere.contains(kind->What.Name)) << kind->What.Name;
}

TEST_F(LogicGraphSheetTest, EveryRowTakesBackWhatItShows)
{
    const JsonValue before = *Lift->WholeData();
    std::size_t tried = 0;
    for (const PropertyNode& row : All())
    {
        const bool settable = !row.Descriptor.ReadOnly && row.Children.empty()
            && row.Descriptor.Kind != PropertyKind::Group && row.Descriptor.Kind != PropertyKind::Unsupported;
        if (!settable || row.Value.empty() || !row.Key.starts_with("$.data.states["))
            continue;
        ++tried;
        const PropertyEditResult result = Give(row.Key, row.Value);
        EXPECT_TRUE(result == PropertyEditResult::Applied || result == PropertyEditResult::Unchanged)
            << row.Key << " refused its own value " << row.Value;
        EXPECT_TRUE(Problems().empty()) << row.Key << " = " << row.Value << ": " << Problems().front();
    }
    EXPECT_GT(tried, 60u);
    EXPECT_EQ(Said(*Lift->WholeData()), Said(before));
}

TEST_F(LogicGraphSheetTest, AStepIsTitledByWhatItDoesAndLeadsWhereItsStateHasSomewhere)
{
    EXPECT_NE(Row(KeyOfStep("settle")).Descriptor.Label.find("settle"), std::string::npos);
    const PropertyNode next = Row(KeyOfStep("settle") + ".next");
    EXPECT_EQ(next.Value, "each");
    EXPECT_NE(std::ranges::find(next.Descriptor.Choices, "arrive"), next.Descriptor.Choices.end());
    EXPECT_EQ(std::ranges::find(next.Descriptor.Choices, "pressed"), next.Descriptor.Choices.end())
        << "nothing leads to a step that begins a flow";
    EXPECT_EQ(Row("$.data.start").Value, "resting");
    EXPECT_EQ(Row("$.data.states[1].exits[0].to").Value, "The graph ends");
}

TEST_F(LogicGraphSheetTest, ANameGivenAgainIsGivenEverywhere)
{
    ASSERT_EQ(Give(KeyOfStep("arrive") + ".key", "park"), PropertyEditResult::Applied);
    EXPECT_EQ(Step("branch").Find("then")->AsString(), "park");
    EXPECT_EQ(Step("open").Find("until")->AsString(), "park");
    ASSERT_EQ(Give("$.data.states[0].key", "idle"), PropertyEditResult::Applied);
    EXPECT_EQ(Lift->WholeData()->Find("start")->AsString(), "idle");
    EXPECT_EQ(Step("park").Find("go_to")->AsString(), "idle");
    ASSERT_EQ(Give("$.data.slots[2].key", "call"), PropertyEditResult::Applied);
    EXPECT_EQ(Said(*State(0).Find("exits")->AsArray()[0].Find("at")), R"({"slot":"call"})");
    ASSERT_EQ(Give("$.data.variables[0].key", "journeys"), PropertyEditResult::Applied);
    EXPECT_EQ(Step("count").Find("set")->AsString(), "journeys");
    ASSERT_EQ(Give("$.data.parameters[0].key", "pause"), PropertyEditResult::Applied);
    EXPECT_EQ(Said(*Step("settle").Find("wait")), R"({"param":"pause"})");
    ASSERT_EQ(Give(KeyOfStep("pressed") + ".as", "ring"), PropertyEditResult::Applied);
    EXPECT_EQ(Step("remember").Find("to")->Find("result")->AsString(), "ring");
    EXPECT_TRUE(Problems().empty()) << Problems().front();

    EXPECT_EQ(Give("$.data.states[1].key", "idle"), PropertyEditResult::Refused) << "taken";
    EXPECT_EQ(Give("$.data.slots[2].key", ""), PropertyEditResult::Refused);
}

TEST_F(LogicGraphSheetTest, WhatLedToADeletedStepLeadsToTheOneAfterIt)
{
    ASSERT_EQ(Properties->Act(KeyOfStep("settle"), "delete", {}), PropertyEditResult::Applied);
    EXPECT_EQ(Step("count").Find("next")->AsString(), "each");
    EXPECT_TRUE(Problems().empty()) << Problems().front();
}

TEST_F(LogicGraphSheetTest, ACopyHasAKeyOfItsOwn)
{
    ASSERT_EQ(Properties->Act(KeyOfStep("settle"), "duplicate", {}), PropertyEditResult::Applied);
    std::set<std::string> keys;
    for (const JsonValue& step : State(1).Find("steps")->AsArray())
        EXPECT_TRUE(keys.insert(step.Find("key")->AsString()).second);
}

TEST_F(LogicGraphSheetTest, EveryKindOfStepOfferedCanBeAdded)
{
    const PropertyNode steps = Row("$.data.states[1].steps");
    const auto add = std::ranges::find(steps.Descriptor.Verbs, "add", &PropertyVerb::Id);
    ASSERT_NE(add, steps.Descriptor.Verbs.end());
    ASSERT_GT(add->Choices.size(), LogicStepKinds().size()) << "each kind, and each verb by its own name";
    for (const std::string& choice : add->Choices)
    {
        const std::size_t had = State(1).Find("steps")->AsArray().size();
        EXPECT_EQ(Properties->Act("$.data.states[1].steps", "add", choice), PropertyEditResult::Applied) << choice;
        EXPECT_EQ(State(1).Find("steps")->AsArray().size(), had + 1) << choice;
    }
    // Only what can be kept so is offered where a state holds.
    const PropertyNode holds = Row("$.data.states[1].holds");
    const auto keep = std::ranges::find(holds.Descriptor.Verbs, "add", &PropertyVerb::Id);
    ASSERT_NE(keep, holds.Descriptor.Verbs.end());
    EXPECT_NE(std::ranges::find(keep->Choices, "joint.motor_hold"), keep->Choices.end());
    EXPECT_EQ(std::ranges::find(keep->Choices, "Wait"), keep->Choices.end());
}

TEST_F(LogicGraphSheetTest, WhatStopsItFromRunningIsSaidAtTheStepItIsAbout)
{
    ASSERT_TRUE(Problems().empty()) << Problems().front();
    ASSERT_EQ(Properties->Act("$.data.states[1].steps", "add", "Wait"), PropertyEditResult::Applied);
    const std::size_t added = State(1).Find("steps")->AsArray().size() - 1;
    EXPECT_EQ(Problems().size(), 1u) << "nothing leads to it yet";
    const std::vector<PropertyNode> all = All();
    const std::string at = std::format("$.data.states[1].steps[{}]!graph0", added);
    EXPECT_NE(std::ranges::find(all, at, &PropertyNode::Key), all.end());
    EXPECT_EQ(std::ranges::find(all, "$.data!", &PropertyNode::Key), all.end()) << "and not again for the whole";
}

TEST_F(LogicGraphSheetTest, AVariablesTypeIsChosenAndTakesWhatNoLongerFitsWithIt)
{
    ASSERT_EQ(Give("$.data.variables[0].type", "entity"), PropertyEditResult::Applied);
    EXPECT_EQ(Lift->WholeData()->Find("variables")->AsArray()[0].Find("starts"), nullptr) << "a number is no entity";
}

TEST_F(LogicGraphSheetTest, OneThatInheritsStatesOnlyWhatItChanges)
{
    std::ofstream(Root / "graphs/express.sdata")
        << R"({ "type": "logic.graph", "version": 1, "extends": "asset://graphs/lift.sdata", "data": {} })";
    (void)ScanAssetsDirectory(Root.generic_string(), Assets.Registry, Assets.Assets.Kinds());
    DataDocument& express = Open(kExpress);
    ASSERT_NE(express.WholeData(), nullptr);
    std::string settle;
    for (const PropertyNode& row : All())
        if (row.Key.ends_with("{settle}.wait") || row.Key.ends_with("{settle}.wait.value"))
            settle = row.Key;
    ASSERT_FALSE(settle.empty()) << "an inherited step is keyed by its key";
    ASSERT_EQ(Give(settle, "0.25"), PropertyEditResult::Applied);
    const std::string stated = Said(*express.Data());
    EXPECT_NE(stated.find("settle"), std::string::npos) << stated;
    EXPECT_EQ(stated.find("race"), std::string::npos) << "what it leaves alone it does not state: " << stated;
}
