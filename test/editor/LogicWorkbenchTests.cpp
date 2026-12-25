// A logic graph worked on as a map: what is shown, what a finished gesture does to the document, and that each
// is one step to undo.

#include "../support/LiftGraphContent.h"

#include "LogicExplorers.h"
#include "LogicWorkbench.h"
#include "data/DataDocument.h"
#include "logic/LogicGraphAdvice.h"
#include "map/LogicMapKeys.h"

#include <core/json/JsonStringify.h>
#include <logic/graph/LogicGraphDesc.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <format>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace
{
constexpr std::string_view kResting = "$.data.states[0]";
constexpr std::string_view kMoving = "$.data.states[1]";

class LogicWorkbenchTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        Bench = std::make_unique<LogicWorkbench>(Project.Assets, Project.Store,
                                                 std::vector<std::filesystem::path>{ Project.Root },
                                                 Project.Vocabulary);
        Open(kLift);
    }

    void TearDown() override
    {
        Project.Sources.DiscardAll();
        Bench.reset();
    }

    void Open(std::string_view path)
    {
        std::string error;
        ASSERT_NE(Bench->Documents.OpenOrFocus(path, error), nullptr) << error;
    }

    const JsonValue::Array& In(std::size_t state, std::string_view list)
    {
        return Bench->Data()->Find("states")->AsArray()[state].Find(list)->AsArray();
    }

    // The map's key for the step `key` of the second state.
    std::string StepBox(std::string_view key)
    {
        const JsonValue::Array& steps = In(1, "steps");
        for (std::size_t i = 0; i < steps.size(); ++i)
            if (steps[i].Find("key")->AsString() == key)
                return std::format("{}.steps[{}]", kMoving, i);
        ADD_FAILURE() << "no step " << key;
        return {};
    }

    std::string Said(std::string_view step, std::string_view member)
    {
        const std::string box = StepBox(step);
        const std::optional<LogicMapPart> part = ParseLogicMapKey(*Bench->Data(), box);
        const JsonValue* held = part ? FindLogicGraphElement(*Bench->Data(), part->Element)->Find(member) : nullptr;
        return held != nullptr ? JsonStringify(*held) : std::string();
    }

    const MapBox* BoxAt(std::string_view key)
    {
        const std::vector<MapBox>& boxes = Bench->Map().Map.Boxes;
        const auto found = std::ranges::find(boxes, key, &MapBox::Key);
        return found != boxes.end() ? &*found : nullptr;
    }

    const MapArrow* ArrowAt(std::string_view key)
    {
        const std::vector<MapArrow>& arrows = Bench->Map().Map.Arrows;
        const auto found = std::ranges::find(arrows, key, &MapArrow::Key);
        return found != arrows.end() ? &*found : nullptr;
    }

    bool Undo()
    {
        const bool could = Bench->Graph()->CanUndo();
        if (could)
            Bench->Graph()->Undo();
        return could;
    }

    LiftGraphContent Project;
    std::unique_ptr<LogicWorkbench> Bench;
};
} // namespace

TEST_F(LogicWorkbenchTest, TheStatesAreJoinedByTheirExitsAndTheStepsThatGoToOne)
{
    EXPECT_FALSE(Bench->Inside());
    const BoxMap& map = Bench->Map().Map;
    ASSERT_EQ(map.Boxes.size(), 3u) << "two states, and the end one exit leads to";
    EXPECT_EQ(map.Boxes[0].Key, kResting);
    EXPECT_EQ(map.Boxes[2].Key, kLogicMapEnd);
    const MapArrow* called = ArrowAt("$.data.states[0].exits[0]");
    ASSERT_NE(called, nullptr);
    EXPECT_EQ(called->From, 0u);
    EXPECT_EQ(called->To, 1u);
    EXPECT_FALSE(called->Label.empty()) << "it says when it is taken";
    const MapArrow* arrives = ArrowAt(StepBox("arrive"));
    ASSERT_NE(arrives, nullptr) << "a step that goes to a state";
    EXPECT_EQ(arrives->To, 0u);
    ASSERT_NE(ArrowAt(StepBox("leave")), nullptr) << "a step that ends the graph";
}

TEST_F(LogicWorkbenchTest, InsideAStateEveryStepIsABoxAndEveryWayOnAWire)
{
    Bench->Take(MapOpen{ std::string(kMoving) });
    ASSERT_EQ(Bench->Inside(), 1u);
    const BoxMap& map = Bench->Map().Map;
    EXPECT_EQ(map.Boxes.size(), In(1, "steps").size() + In(1, "holds").size() + In(1, "exits").size());
    const std::string branch = StepBox("branch");
    const MapArrow* then = ArrowAt(branch + "#then");
    ASSERT_NE(then, nullptr);
    EXPECT_EQ(map.Boxes[then->To].Key, StepBox("arrive"));
    const MapBox* box = BoxAt(branch);
    ASSERT_NE(box, nullptr);
    ASSERT_TRUE(then->Outlet);
    EXPECT_EQ(box->Outlets[*then->Outlet].Key, "then");
    EXPECT_NE(ArrowAt(StepBox("race") + "#first_of.1.do"), nullptr);
    std::set<std::string> keys;
    for (const MapArrow& arrow : map.Arrows)
        EXPECT_TRUE(keys.insert(arrow.Key).second) << arrow.Key;

    Bench->Leave();
    EXPECT_FALSE(Bench->Inside());
    EXPECT_EQ(Bench->Selected(), std::vector<std::string>{ std::string(kMoving) }) << "where one came from";
}

TEST_F(LogicWorkbenchTest, AGraphOfOneStateOpensInsideIt)
{
    Project.Write("graphs/plain.sdata", LogicGraphDocument(R"({ "states": [{ "key": "running",
        "steps": [{ "key": "begin", "on_enter": true }] }] })"));
    Project.Discover();
    Open("asset://graphs/plain.sdata");
    EXPECT_EQ(Bench->Inside(), 0u);
    const std::uint64_t inside = Bench->Place();
    Open(kLift);
    EXPECT_FALSE(Bench->Inside());
    EXPECT_NE(Bench->Place(), inside);
}

TEST_F(LogicWorkbenchTest, ABoxStaysWhereItIsPutAndThatIsOneStep)
{
    const std::uint64_t before = Bench->Map().Revision;
    Bench->Take(MapMove{ { { std::string(kResting), Vec2d(40.0f, 60.0f) }, { std::string(kMoving), Vec2d(400.0f, 60.0f) } } });
    ASSERT_NE(BoxAt(kMoving), nullptr);
    EXPECT_NE(Bench->Map().Revision, before);
    ASSERT_TRUE(BoxAt(kMoving)->At);
    EXPECT_FLOAT_EQ(BoxAt(kMoving)->At->X, 400.0f);
    EXPECT_TRUE(Bench->Problems().empty() || Bench->Problems().front().Severity == ProblemSeverity::Info)
        << "running reads nothing of it: " << Bench->Problems().front().Message;
    ASSERT_TRUE(Undo());
    EXPECT_FALSE(BoxAt(kResting)->At);
    EXPECT_FALSE(BoxAt(kMoving)->At);
}

TEST_F(LogicWorkbenchTest, AWireIsDrawnLedElsewhereAndCut)
{
    Bench->Enter(1);
    const std::string settle = StepBox("settle");
    EXPECT_FALSE(Bench->Take(MapConnect{ .From = settle, .Outlet = "next", .To = StepBox("arrive") }));
    EXPECT_EQ(Said("settle", "next"), R"("arrive")");
    EXPECT_EQ(Bench->Selected(), std::vector<std::string>{ settle + "#next" });
    EXPECT_EQ(Bench->ShownPath(), settle) << "the card is the step's";
    EXPECT_EQ(Bench->Focus(), settle + ".next") << "at the wire's own row";

    Bench->Take(MapReconnect{ .Arrow = settle + "#next", .To = StepBox("each") });
    EXPECT_EQ(Said("settle", "next"), R"("each")");
    Bench->Take(MapReconnect{ .Arrow = settle + "#next", .To = std::nullopt });
    EXPECT_EQ(Said("settle", "next"), "");
    EXPECT_TRUE(Bench->Selected().empty()) << "what is gone is not selected";

    const std::string pressed = StepBox("pressed");
    Bench->Take(MapConnect{ .From = settle, .Outlet = "next", .To = pressed });
    EXPECT_EQ(Said("settle", "next"), "") << "nothing leads to where a flow begins";
}

TEST_F(LogicWorkbenchTest, AWireLetGoOnTheGroundWaitsForAStepAndThenLeadsToIt)
{
    Bench->Enter(1);
    const std::size_t had = In(1, "steps").size();
    EXPECT_TRUE(Bench->Take(MapConnect{ .From = StepBox("branch"), .Outlet = "then", .To = std::nullopt,
                                        .At = Vec2d(500.0f, 80.0f) }));
    EXPECT_EQ(In(1, "steps").size(), had) << "nothing until one is chosen";
    Bench->AddStep("Wait");
    ASSERT_EQ(In(1, "steps").size(), had + 1);
    ASSERT_EQ(Bench->Selected().size(), 1u);
    const MapBox* added = BoxAt(Bench->Selected().front());
    ASSERT_NE(added, nullptr);
    ASSERT_TRUE(added->At);
    EXPECT_FLOAT_EQ(added->At->X, 500.0f);
    const std::optional<LogicGraphElement> step = Bench->SelectedElement();
    const std::string key = FindLogicGraphElement(*Bench->Data(), *step)->Find("key")->AsString();
    EXPECT_EQ(Said("branch", "then"), std::format("\"{}\"", key));
    EXPECT_EQ(Said(key, "next"), R"("arrive")") << "between it and what it led to";
    ASSERT_TRUE(Undo());
    EXPECT_EQ(In(1, "steps").size(), had);
    EXPECT_EQ(Said("branch", "then"), R"("arrive")");
}

TEST_F(LogicWorkbenchTest, AStepChosenFollowsTheOneSelectedOrStandsAlone)
{
    Bench->Enter(1);
    Bench->Select({ StepBox("count") });
    Bench->AddStep("Wait");
    EXPECT_NE(Said("count", "next"), R"("settle")");
    ASSERT_TRUE(Undo());
    // Nothing goes on from where a flow ends, so the step is one of its own.
    Bench->Select({ StepBox("leave") });
    const std::size_t had = In(1, "steps").size();
    Bench->AddStep("Wait");
    EXPECT_EQ(In(1, "steps").size(), had + 1);
    Bench->AddHold("joint.motor_hold");
    EXPECT_EQ(In(1, "holds").size(), 2u);
}

TEST_F(LogicWorkbenchTest, AStateIsMadeWhereAnArrowIsLetGo)
{
    Bench->Take(MapConnect{ .From = std::string(kResting), .Outlet = std::nullopt, .To = std::nullopt,
                            .At = Vec2d(300.0f, 300.0f) });
    ASSERT_EQ(Bench->Data()->Find("states")->AsArray().size(), 3u);
    const std::string key = Bench->Data()->Find("states")->AsArray()[2].Find("key")->AsString();
    EXPECT_EQ(In(0, "exits").back().Find("to")->AsString(), key);
    Bench->StartHere();
    EXPECT_EQ(Bench->Data()->Find("start")->AsString(), key);
    Bench->Take(MapReconnect{ .Arrow = "$.data.states[0].exits[0]", .To = std::string(kLogicMapEnd) });
    EXPECT_EQ(In(0, "exits").front().Find("to"), nullptr);
    EXPECT_TRUE(In(0, "exits").front().Find("end")->AsBool());
}

TEST_F(LogicWorkbenchTest, DeletingSeveralIsOneStep)
{
    Bench->Enter(1);
    const JsonValue before = *Bench->Data();
    const std::size_t had = In(1, "steps").size();
    Bench->Select({ StepBox("count"), StepBox("tell"), StepBox("race") + "#first_of.0.do" });
    ASSERT_EQ(Bench->Selected().size(), 3u);
    Bench->DeleteSelected();
    EXPECT_EQ(In(1, "steps").size(), had - 2);
    EXPECT_EQ(Said("start", "next"), R"("settle")") << "what led to it leads on";
    EXPECT_EQ(Said("race", "first_of"), R"([{"do":"timeout"}])");
    EXPECT_TRUE(Bench->Selected().empty());
    ASSERT_TRUE(Undo());
    EXPECT_EQ(JsonStringify(*Bench->Data()), JsonStringify(before));
}

TEST_F(LogicWorkbenchTest, AGraphThatInheritsStatesOnlyWhatItsMapChanges)
{
    Project.WriteExpress();
    Open(kExpress);
    ASSERT_EQ(Bench->Map().Map.Boxes.size(), 3u) << "it has all it inherits";
    Bench->Enter(1);
    Bench->Select({ StepBox("settle") });
    EXPECT_EQ(Bench->ShownPath(), "$.data.states{moving}.steps{settle}") << "as its sheet is keyed";
    Bench->Take(MapMove{ { { StepBox("settle"), Vec2d(10.0f, 20.0f) } } });
    const std::string stated = JsonStringify(*Bench->Graph()->Data());
    EXPECT_NE(stated.find("drawn_at"), std::string::npos) << stated;
    EXPECT_EQ(stated.find("race"), std::string::npos) << stated;
}

TEST_F(LogicWorkbenchTest, AProblemIsOnTheBoxItIsAboutAndShownFromTheList)
{
    Bench->Enter(1);
    Bench->Select({});
    Bench->AddStep("Wait");
    const std::string added = Bench->Selected().front();
    ASSERT_NE(BoxAt(added), nullptr);
    EXPECT_EQ(BoxAt(added)->Tone, MapTone::Failed) << "nothing leads to it";
    const std::vector<Problem> problems = Bench->Problems();
    const auto wrong = std::ranges::find(problems, ProblemSeverity::Error, &Problem::Severity);
    ASSERT_NE(wrong, problems.end());
    EXPECT_EQ(wrong->Location, added);
    Bench->Leave();
    EXPECT_EQ(BoxAt(kMoving)->Tone, MapTone::Failed) << "and on the state it is in";
    Bench->Reveal(wrong->Location);
    EXPECT_EQ(Bench->Inside(), 1u);
    EXPECT_EQ(Bench->Selected(), std::vector<std::string>{ added });
}

TEST_F(LogicWorkbenchTest, AWaitForWhatCanBeMissedIsAdvisedOnOnceItsQueryIsKnown)
{
    const std::vector<LogicGraphProblem> advice = AdviseOnLogicGraph(*Bench->Data(), Bench->Outline()->Names());
    ASSERT_EQ(advice.size(), 1u) << "the one step that waits for an event";
    EXPECT_EQ(advice.front().Path, StepBox("listen"));
    Bench->Enter(1);
    EXPECT_EQ(BoxAt(StepBox("listen"))->Tone, MapTone::Warned);
    for (const Problem& problem : Bench->Problems())
        EXPECT_EQ(problem.Severity, ProblemSeverity::Info) << problem.Message;
}

TEST_F(LogicWorkbenchTest, TheExplorersListTheGraphAndEverythingAStateTakes)
{
    ASSERT_EQ(Bench->Graphs().size(), 1u);
    EXPECT_EQ(Bench->Graphs().front().AssetPath, kLift);
    const std::vector<OutlineNode> elements = LogicElementNodes(*Bench->Data(), *Bench->Outline(), Bench->Selected());
    EXPECT_EQ(elements.size(), 2u + 1u + In(1, "steps").size() + In(1, "holds").size() + In(1, "exits").size());
    for (const OutlineNode& node : elements)
    {
        EXPECT_FALSE(node.Label.empty()) << node.Key;
        EXPECT_TRUE(ParseLogicMapKey(*Bench->Data(), node.Key)) << node.Key;
    }
    Bench->Enter(1);
    for (const OutlineNode& node : LogicStepNodes(*Bench->Outline(), 1))
    {
        if (node.Key.starts_with(kLogicGroupKey))
            continue;
        EXPECT_FALSE(node.Note.empty()) << node.Key << " says nothing of what it does";
        const LogicStepChosen chosen = LogicStepOfNode(node.Key);
        const std::string_view list = chosen.Held ? "holds" : "steps";
        const std::size_t had = In(1, list).size();
        if (chosen.Held)
            Bench->AddHold(chosen.Choice);
        else
            Bench->AddStep(chosen.Choice);
        EXPECT_EQ(In(1, list).size(), had + 1) << node.Key;
    }
}
