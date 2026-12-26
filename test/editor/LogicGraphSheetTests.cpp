// A graph edited as a sheet, through the same document, properties and undo as any other data: every row
// is one the graph's own words lay out, and an edit that would break what names something carries it along.

#include "../support/LooseContent.h"

#include "data/DataDocumentSet.h"
#include "data/DataDocumentSheet.h"
#include "data/DataProperties.h"
#include "data/DataSubtypeAuthoring.h"
#include "documents/DocumentSourceSet.h"
#include "logic/LogicGraphAuthoring.h"
#include "logic/LogicGraphCheck.h"
#include "prompts/PromptQueue.h"
#include "properties/PropertyTree.h"
#include "vocabulary/ProjectVocabulary.h"

#include <assets/runtime/RuntimeAssets.h>
#include <core/assets/AssetRegistry.h>
#include <core/json/JsonParser.h>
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
constexpr std::string_view kExpressDocument =
    R"({ "type": "logic.graph", "version": 1, "extends": "asset://graphs/lift.sdata", "data": {} })";

constexpr std::string_view kInheritedPauseTime = "$.data.states{moving}.steps{pause}.wait.value";

// A step and an exit that each read what they heard, both by the name "press".
constexpr std::string_view kDoorData = R"({
  "slots": [{ "key": "button" }],
  "variables": [{ "key": "caller", "type": "entity" }],
  "states": [
    { "key": "waiting", "steps": [{ "key": "begin", "on_enter": true, "next": "leave" }, { "key": "leave", "go_to": "shut" }] },
    { "key": "shut",
      "exits": [{ "key": "left", "on_event": "sensor.exit", "at": { "slot": "button" }, "as": "press",
                  "when": [{ "not": { "gone": { "result": "press", "member": "activator" } } }], "to": "waiting" },
                { "key": "bored", "when": [{ "gone": { "variable": "caller" } }], "to": "waiting" }],
      "steps": [
        { "key": "pressed", "on_event": "sensor.enter", "at": { "slot": "button" }, "as": "press",
          "when": [{ "not": { "gone": { "result": "press", "member": "activator" } } }], "next": "remember" },
        { "key": "remember", "set": "caller", "to": { "result": "press", "member": "activator" } },
        { "key": "again", "on_event": "sensor.enter", "at": { "slot": "button" }, "as": "other" } ] } ]
})";

// One of every kind of step, and something that names each thing there is to name.
constexpr std::string_view kLiftData = R"({
  "parameters": [{ "key": "settle", "default": 1.5 }],
  "slots": [{ "key": "car", "component": "sencha.physics.joint" }, { "key": "doors", "most": 4 }, { "key": "button" }],
  "variables": [{ "key": "trips", "type": "integer", "starts": 0 }, { "key": "caller", "type": "entity" }],
  "start": "resting",
  "states": [
    { "key": "resting",
      "exits": [{ "key": "called", "on_event": "sensor.enter", "at": { "slot": "button" }, "to": "moving" }] },
    { "key": "moving",
      "holds": [{ "key": "shut", "hold": "joint.motor_hold", "arguments": { "joint": { "slot": "car" }, "mode": { "const": "position" }, "target": 0.0 } }],
      "exits": [{ "key": "lost", "when": [{ "gone": { "slot": "car" } }], "end": true }],
      "steps": [
        { "key": "start", "on_enter": true, "next": "count" },
        { "key": "count", "set": "trips", "to": 1, "next": "settle" },
        { "key": "settle", "wait": { "param": "settle" }, "next": "each" },
        { "key": "each", "for_each": "doors", "as": "door", "do": "open", "next": "branch" },
        { "key": "open", "hold": "joint.motor_hold", "arguments": { "joint": { "result": "door" }, "mode": { "const": "position" }, "target": 1.0 }, "until": "arrive" },
        { "key": "branch", "if": { "value": { "variable": "trips" }, "above": 3 }, "then": "arrive", "else": "pick" },
        { "key": "pick", "choose": "random", "options": [{ "do": "both" }, { "do": "race" }], "none": "both" },
        { "key": "both", "all_of": ["pause", "pause_too"], "next": "arrive" },
        { "key": "pause", "wait": 1.0 },
        { "key": "pause_too", "wait_until": [{ "gone": { "slot": "button" } }] },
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

    // Shows a graph written now in place of the lift.
    DataDocument& Show(std::string_view name, const std::string& document)
    {
        std::ofstream(Root / std::format("graphs/{}.sdata", name)) << document;
        (void)ScanAssetsDirectory(Root.generic_string(), Assets.Registry, Assets.Assets.Kinds());
        Lift = &Open(std::format("asset://graphs/{}.sdata", name));
        return *Lift;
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

    static bool Offers(const PropertyNode& node, std::string_view verb)
    {
        return std::ranges::find(node.Descriptor.Verbs, verb, &PropertyVerb::Id) != node.Descriptor.Verbs.end();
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
    for (const std::string_view noKey : { "", "two words", "a}b" })
        EXPECT_EQ(Give("$.data.slots[2].key", noKey), PropertyEditResult::Refused) << noKey;
}

TEST_F(LogicGraphSheetTest, AnAnswerGivenAnotherNameIsReadByItWhereItCanBeRead)
{
    Show("door", DocumentOf(kDoorData));
    ASSERT_TRUE(Problems().empty()) << Problems().front();
    const auto readBy = [this](std::string_view list, std::size_t index) {
        const std::string said = Said(*State(1).Find(list)->AsArray()[index].Find("when"));
        return said.substr(said.find(R"("result":)"), std::string_view(R"("result":"press")").size());
    };
    ASSERT_EQ(Give(KeyOfStep("pressed") + ".as", "shove"), PropertyEditResult::Applied);
    EXPECT_EQ(Step("remember").Find("to")->Find("result")->AsString(), "shove");
    EXPECT_EQ(readBy("steps", 0), R"("result":"shove")") << "a step reads what it heard itself";
    EXPECT_EQ(readBy("exits", 0), R"("result":"press")") << "this one heard something of its own by that name";

    ASSERT_EQ(Give("$.data.states[1].exits[0].as", "leave"), PropertyEditResult::Applied);
    EXPECT_EQ(readBy("exits", 0), R"("result":"leave")");
    EXPECT_EQ(readBy("steps", 0), R"("result":"shove")");
    EXPECT_TRUE(Problems().empty()) << Problems().front();

    EXPECT_EQ(Give(KeyOfStep("pressed") + ".as", "other"), PropertyEditResult::Refused) << "taken";
    EXPECT_EQ(Step("remember").Find("to")->Find("result")->AsString(), "shove");
}

TEST_F(LogicGraphSheetTest, ACopyOfAStepReadsItsOwnAnswer)
{
    Show("door", DocumentOf(kDoorData));
    ASSERT_EQ(Properties->Act(KeyOfStep("pressed"), "duplicate", {}), PropertyEditResult::Applied);
    const JsonValue& copy = Step("pressed_2");
    EXPECT_EQ(copy.Find("as")->AsString(), "press_2");
    EXPECT_NE(Said(*copy.Find("when")).find(R"("result":"press_2")"), std::string::npos) << Said(copy);
    EXPECT_NE(Said(*Step("pressed").Find("when")).find(R"("result":"press")"), std::string::npos);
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

TEST_F(LogicGraphSheetTest, AGraphThatRunsAnotherIsReadWithThatOneAsItIs)
{
    // What the inner one spawns does not load here, as a game's own prefab may not.
    std::filesystem::create_directories(Root / "prefabs");
    std::ofstream(Root / "prefabs/broken.smap") << "no scene";
    const std::string inner = DocumentOf(R"({ "slots": [{ "key": "door" }], "states": [{ "key": "one", "steps": [
        { "key": "begin", "on_enter": true, "next": "keep" },
        { "key": "keep", "hold": "scene.spawn_hold", "next": "end",
          "arguments": { "scene": { "asset": "asset://prefabs/broken.smap" }, "at": { "slot": "door" } } },
        { "key": "end", "end": true }] }] })");
    const auto running = [](std::string_view graph) {
        return DocumentOf(std::format(R"({{ "states": [{{ "key": "one", "steps": [{{ "key": "begin", "on_enter": true, "next": "run" }},
            {{ "key": "run", "graph": {{ "data": "asset://graphs/{}.sdata" }}, "slots": {{ "door": {{ "port": "self" }} }} }}] }}] }})", graph));
    };
    Show("inner", inner);
    DataDocument& outer = Show("outer", running("inner"));
    EXPECT_TRUE(Problems().empty()) << Problems().front();

    Lift = &Open("asset://graphs/inner.sdata");
    ASSERT_EQ(Give("$.data.slots[0].key", "entrance"), PropertyEditResult::Applied);
    Lift = &Open(outer.VirtualPath());
    std::string said;
    for (const std::string& problem : Problems())
        said += problem + "\n";
    EXPECT_NE(said.find("no slot 'door'"), std::string::npos) << "the other is read with what is not saved yet: " << said;
    EXPECT_NE(said.find("slot 'entrance' is not given"), std::string::npos) << said;

    Show("lost", running("nowhere"));
    EXPECT_EQ(Problems().size(), 1u);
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
    DataDocument& express = Show("express", std::string(kExpressDocument));
    ASSERT_NE(express.WholeData(), nullptr);
    ASSERT_EQ(Give(kInheritedPauseTime, "0.25"), PropertyEditResult::Applied);
    const std::string stated = Said(*express.Data());
    EXPECT_NE(stated.find("pause"), std::string::npos) << stated;
    EXPECT_EQ(stated.find("race"), std::string::npos) << "what it leaves alone it does not state: " << stated;
}

TEST_F(LogicGraphSheetTest, AnInheritedStateKeepsItsNameAndCanBeTakenAway)
{
    DataDocument& express = Show("express", std::string(kExpressDocument));
    const auto names = [&](std::string_view key) {
        return std::ranges::any_of(express.WholeData()->Find("states")->AsArray(), [&](const JsonValue& state) {
            return state.Find("key")->AsString() == key;
        });
    };
    EXPECT_TRUE(Row("$.data.states{resting}.key").Descriptor.ReadOnly);
    EXPECT_EQ(Give("$.data.states{resting}.key", "idle"), PropertyEditResult::Refused);
    EXPECT_TRUE(names("resting"));

    ASSERT_EQ(Properties->Act("$.data.states{moving}", "remove", {}), PropertyEditResult::Applied);
    EXPECT_FALSE(names("moving"));
    EXPECT_TRUE(names("resting"));
}

TEST_F(LogicGraphSheetTest, WhatOneThatInheritsChangedCanBeRevertedToWhatItInherits)
{
    DataDocument& express = Show("express", std::string(kExpressDocument));
    constexpr std::string_view pause = "$.data.states{moving}.steps{pause}";
    EXPECT_FALSE(Offers(Row(pause), "revert")) << "nothing is set here to revert";
    ASSERT_EQ(Give(kInheritedPauseTime, "0.25"), PropertyEditResult::Applied);
    ASSERT_TRUE(Offers(Row(pause), "revert"));
    ASSERT_EQ(Give("$.data.start", "moving"), PropertyEditResult::Applied);
    ASSERT_TRUE(Offers(Row("$.data.start"), "revert"));

    ASSERT_EQ(Properties->Act(pause, "revert", {}), PropertyEditResult::Applied);
    ASSERT_EQ(Properties->Act("$.data.start", "revert", {}), PropertyEditResult::Applied);
    EXPECT_EQ(Said(*express.Data()), "{}");
    EXPECT_EQ(express.WholeData()->Find("start")->AsString(), "resting");
}

TEST_F(LogicGraphSheetTest, WhatOneThatInheritsClearedCanBeRevertedToWhatItInherits)
{
    DataDocument& express = Show("express", std::string(kExpressDocument));
    constexpr std::string_view tell = "$.data.states{moving}.steps{tell}";
    ASSERT_EQ(Give(std::string(tell) + ".next", "Ends"), PropertyEditResult::Applied);
    ASSERT_NE(Said(*express.Data()).find("null"), std::string::npos) << "it says only that there is none";
    ASSERT_TRUE(Offers(Row(tell), "revert"));
    ASSERT_EQ(Properties->Act(tell, "revert", {}), PropertyEditResult::Applied);
    EXPECT_EQ(Said(*express.Data()), "{}");
}

TEST_F(LogicGraphSheetTest, AnExitThatWaitsForNoEventSaysNothingOfOne)
{
    constexpr std::string_view called = "$.data.states[0].exits[0]";
    const std::string at = std::string(called) + ".at";
    const auto shows = [&](std::string_view key) {
        return std::ranges::any_of(All(), [&](const PropertyNode& row) { return row.Key.starts_with(key); });
    };
    ASSERT_TRUE(shows(at));
    ASSERT_EQ(Give(std::string(called) + ".on_event", "Nothing"), PropertyEditResult::Applied);
    const JsonValue& exit = State(0).Find("exits")->AsArray()[0];
    EXPECT_EQ(exit.Find("at"), nullptr) << Said(exit);
    EXPECT_FALSE(shows(at));
    EXPECT_FALSE(shows(std::string(called) + ".anywhere"));
    EXPECT_FALSE(shows(std::string(called) + ".as"));
    EXPECT_TRUE(shows(std::string(called) + ".when"));
}

TEST_F(LogicGraphSheetTest, ATypedNumberIsKeptWhenItIsSetByNothingAgain)
{
    const std::string weight = KeyOfStep("pick") + ".options.0.weight";
    ASSERT_EQ(Give(weight, "5"), PropertyEditResult::Applied);
    ASSERT_EQ(Row(weight + ".param").Value, "Nothing");
    (void)Give(weight + ".param", "Nothing");
    EXPECT_EQ(Row(weight).Value, "5");
    ASSERT_EQ(Give(weight + ".param", "settle"), PropertyEditResult::Applied);
    ASSERT_EQ(Give(weight + ".param", "Nothing"), PropertyEditResult::Applied);
    EXPECT_NE(Row(weight).Value, "5");
}

TEST_F(LogicGraphSheetTest, AProblemIsAtTheSlotOrStepItNamesAndNotOneNamedAlike)
{
    const auto problemsAt = [this](std::string_view data) {
        std::vector<std::string> at;
        for (const DataValidationError& problem :
             CheckLogicGraph(*JsonParse(data), kLift, Vocabulary.Names().Names(), Assets.Registry, Store))
            at.push_back(problem.Path);
        return at;
    };
    EXPECT_EQ(problemsAt(R"({
        "slots": [{ "key": "car" }, { "key": "gate", "component": "test.never_registered" }],
        "states": [{ "key": "shut" }] })"),
              std::vector<std::string>{ "$.data.slots[1]" });
    EXPECT_EQ(problemsAt(R"({
        "states": [{ "key": "shut", "steps": [{ "key": "pause", "wait": 1.0 }, { "key": "pause-2", "wait": 1.0 }] }] })"),
              (std::vector<std::string>{ "$.data.states[0].steps[0]", "$.data.states[0].steps[1]" }));
}

TEST_F(LogicGraphSheetTest, ANameGivenAgainIsOneStepToUndo)
{
    const std::string before = Said(*Lift->Data());
    ASSERT_EQ(Give("$.data.states[1].key", "travelling"), PropertyEditResult::Applied);
    ASSERT_NE(Said(*Lift->Data()), before);
    Store.StepDocument(Lift->VirtualPath(), DocumentStep::Undo);
    EXPECT_EQ(Said(*Lift->Data()), before);
}

TEST_F(LogicGraphSheetTest, ANewGraphIsMadeEditedSavedAndReadAgainAsItWas)
{
    std::string error;
    Lift = Set->Create(kLogicGraphType, "graphs/bell", error);
    ASSERT_NE(Lift, nullptr) << error;
    const std::string path = Lift->VirtualPath();
    ASSERT_EQ(Properties->Act("$.data.states", "add", {}), PropertyEditResult::Applied);
    ASSERT_EQ(Properties->Act("$.data.states[0].steps", "add", "Wait"), PropertyEditResult::Applied);
    ASSERT_EQ(Give("$.data.states[0].key", "ringing"), PropertyEditResult::Applied);
    const std::string edited = Said(*Lift->Data());
    ASSERT_FALSE(Lift->IsSemanticallyValid());
    EXPECT_NE(Lift->ValidationErrors().front().Message.find("nothing leads to it"), std::string::npos)
        << Lift->ValidationErrors().front().Message;
    ASSERT_EQ(Sources.Save(Set->RefOf(*Lift)).Status, DocumentSaveStatus::SavedWithProblems)
        << "nothing leads to its one step yet";

    ASSERT_TRUE(Set->Close(*Set->IndexOf(path), DirtyDisposition::Discard, error)) << error;
    Lift = &Open(path);
    EXPECT_EQ(Said(*Lift->Data()), edited);
    EXPECT_NE(edited.find("ringing"), std::string::npos);
}

TEST_F(LogicGraphSheetTest, WhatIsWrongInEachOpenGraphIsListedAtItsStep)
{
    PromptQueue prompts;
    DataDocumentSheet sheet(*Set, prompts, [&](DataSubtypeAuthoringRegistry& registry) {
        (void)registry.Register(CreateLogicGraphAuthoring(Assets, Store, Vocabulary));
    }, nullptr);
    EXPECT_TRUE(sheet.Problems().empty()) << sheet.Problems().front().Message;
    ASSERT_EQ(Properties->Act("$.data.states[1].steps", "add", "Wait"), PropertyEditResult::Applied);
    const std::size_t added = State(1).Find("steps")->AsArray().size() - 1;
    Show("door", DocumentOf(R"({ "states": [{ "key": "shut", "steps": [{ "key": "lost", "wait": 1.0 }] }] })"));

    const std::vector<Problem> problems = sheet.Problems();
    ASSERT_EQ(problems.size(), 2u);
    EXPECT_EQ(problems[0].Location, std::format("$.data.states[1].steps[{}]", added));
    EXPECT_TRUE(problems[0].Message.starts_with("lift.sdata: ")) << problems[0].Message;
    EXPECT_EQ(problems[1].Location, "$.data.states[0].steps[0]") << "the one that is not shown is checked as well";
}
