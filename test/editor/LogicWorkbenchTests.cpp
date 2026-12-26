// A logic graph worked on as a map: what is shown, what a finished gesture does to the document, and that each
// is one step to undo.

#include "../support/LiftGraphContent.h"

#include "LogicExplorers.h"
#include "LogicWorkbench.h"
#include "data/DataDocument.h"
#include "json/JsonObjectEdit.h"
#include "logic/LogicGraphAdvice.h"
#include "logic/LogicGraphCheck.h"
#include "map/LogicMapKeys.h"

#include <core/json/JsonParser.h>
#include <core/json/JsonStringify.h>
#include <logic/graph/LogicGraphDesc.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace
{
constexpr std::string_view kResting = "$.data.states{resting}";
constexpr std::string_view kMoving = "$.data.states{moving}";

class LogicWorkbenchTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        Bench = std::make_unique<LogicWorkbench>(Project.Readings, Project.Store,
                                                 std::vector<std::filesystem::path>{ Project.Root });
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
    static std::string StepBox(std::string_view key) { return std::format("{}.steps{{{}}}", kMoving, key); }

    // Where problems and an ordinary sheet say that step is.
    std::string StepPath(std::string_view key)
    {
        const JsonValue::Array& steps = In(1, "steps");
        for (std::size_t i = 0; i < steps.size(); ++i)
            if (steps[i].Find("key")->AsString() == key)
                return std::format("$.data.states[1].steps[{}]", i);
        ADD_FAILURE() << "no step " << key;
        return {};
    }

    bool HasStep(std::string_view key)
    {
        return std::ranges::any_of(In(1, "steps"), [&](const JsonValue& step) {
            return step.Find("key")->AsString() == key;
        });
    }

    std::vector<DataValidationError> Wrong()
    {
        return CheckLogicGraph(*Bench->Data(), Bench->Graph()->VirtualPath(), Project.Vocabulary.Names().Names(),
                               Project.Assets.Registry, Project.Store);
    }

    void Change(const std::function<void(JsonValue& data)>& change)
    {
        JsonValue data = *Bench->Data();
        change(data);
        ASSERT_TRUE(Bench->Documents.ApplyWhole(*Bench->Graph(), std::move(data), DataEdit::Step));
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

    void Redo()
    {
        ASSERT_TRUE(Bench->Graph()->CanRedo());
        Bench->Graph()->Redo();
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
    const MapArrow* called = ArrowAt("$.data.states{resting}.exits{called}");
    ASSERT_NE(called, nullptr);
    EXPECT_EQ(called->From, 0u);
    EXPECT_EQ(called->To, 1u);
    EXPECT_TRUE(called->Label.starts_with("called: ") && called->Label.size() > std::string_view("called: ").size())
        << called->Label << ": its name first, then when it is taken";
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
    EXPECT_TRUE(Wrong().empty()) << "running reads nothing of it: " << Wrong().front().Message;
    ASSERT_TRUE(Undo());
    EXPECT_FALSE(BoxAt(kResting)->At);
    EXPECT_FALSE(BoxAt(kMoving)->At);
}

TEST_F(LogicWorkbenchTest, NothingThatRunsReadsWhereAStepAHoldOrAnExitIsDrawn)
{
    Bench->Enter(1);
    const std::vector<std::string> boxes{ StepBox("settle"), StepBox("pressed"), StepBox("open"),
                                          std::format("{}.holds{{shut}}", kMoving), std::format("{}.exits{{lost}}", kMoving) };
    MapMove move;
    for (const std::string& box : boxes)
        move.Places.push_back({ box, Vec2d(40.0f, 60.0f) });
    Bench->Take(move);
    for (const std::string& box : boxes)
        EXPECT_TRUE(BoxAt(box)->At) << box;
    for (const DataValidationError& wrong : Wrong())
        ADD_FAILURE() << wrong.Path << ": " << wrong.Message;
}

TEST_F(LogicWorkbenchTest, ABoxPutByHandIsLaidOutAgainAloneOrWithAllThatIsShown)
{
    Bench->Enter(1);
    EXPECT_FALSE(Bench->CanLayOutAgain());
    Bench->Take(MapMove{ { { StepBox("settle"), Vec2d(10.0f, 20.0f) }, { StepBox("count"), Vec2d(30.0f, 20.0f) },
                           { StepBox("tell"), Vec2d(50.0f, 20.0f) } } });
    Bench->Select({ StepBox("settle") });
    Bench->LayOutAgain();
    EXPECT_FALSE(BoxAt(StepBox("settle"))->At);
    EXPECT_TRUE(BoxAt(StepBox("count"))->At);
    EXPECT_FALSE(Bench->CanLayOutAgain()) << "the one selected is where the map puts it";
    Bench->Select({});
    Bench->LayOutAgain();
    EXPECT_FALSE(BoxAt(StepBox("count"))->At);
    EXPECT_FALSE(BoxAt(StepBox("tell"))->At);
    ASSERT_TRUE(Undo());
    EXPECT_TRUE(BoxAt(StepBox("count"))->At) << "one step";
    EXPECT_TRUE(BoxAt(StepBox("tell"))->At);
}

TEST_F(LogicWorkbenchTest, AGraphIsReadOnceForEveryViewOfItUntilItChanges)
{
    const std::shared_ptr<const LogicGraphReading> read = Project.Readings.Of(*Bench->Graph());
    EXPECT_EQ(Bench->Outline(), read->Outline.get());
    EXPECT_EQ(Project.Readings.Of(*Bench->Graph()), read);
    Bench->Take(MapMove{ { { std::string(kResting), Vec2d(40.0f, 60.0f) } } });
    EXPECT_NE(Project.Readings.Of(*Bench->Graph()), read);
    EXPECT_EQ(Bench->Outline(), Project.Readings.Of(*Bench->Graph())->Outline.get());
}

TEST_F(LogicWorkbenchTest, AWireIsDrawnLedElsewhereAndCut)
{
    Bench->Enter(1);
    const std::string settle = StepBox("settle");
    EXPECT_FALSE(Bench->Take(MapConnect{ .From = settle, .Outlet = "next", .To = StepBox("arrive") }));
    EXPECT_EQ(Said("settle", "next"), R"("arrive")");
    EXPECT_EQ(Bench->Selected(), std::vector<std::string>{ settle + "#next" });
    EXPECT_EQ(Bench->ShownPath(), StepPath("settle")) << "the card is the step's";
    EXPECT_EQ(Bench->Focus(), StepPath("settle") + ".next") << "at the wire's own row";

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
    ASSERT_NE(BoxAt(Bench->Selected().front()), nullptr);
    EXPECT_EQ(BoxAt(Bench->Selected().front())->At, Vec2d(300.0f, 300.0f));
    Bench->StartHere();
    EXPECT_EQ(Bench->Data()->Find("start")->AsString(), key);
    Bench->Take(MapReconnect{ .Arrow = "$.data.states{resting}.exits{called}", .To = std::string(kLogicMapEnd) });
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

TEST_F(LogicWorkbenchTest, AStepAddedToAGraphThatInheritsIsAllThatItStates)
{
    Project.WriteExpress();
    Open(kExpress);
    Bench->Enter(1);
    Bench->Select({ StepBox("count") });
    Bench->AddStep("Wait");
    EXPECT_NE(Said("count", "next"), R"("settle")");
    std::string stated = JsonStringify(*Bench->Graph()->Data());
    EXPECT_EQ(stated.find("race"), std::string::npos) << stated;
    Bench->Select({ StepBox("tell") });
    Bench->DuplicateSelected();
    stated = JsonStringify(*Bench->Graph()->Data());
    EXPECT_NE(stated.find("tell_2"), std::string::npos) << stated;
    EXPECT_EQ(stated.find("race"), std::string::npos) << stated;
}

TEST_F(LogicWorkbenchTest, WhatIsSelectedStaysTheSameWhenOthersComeAndGo)
{
    Bench->Enter(1);
    const std::vector<std::string> settle{ StepBox("settle") };
    Bench->Select({ StepBox("count") });
    Bench->DeleteSelected();
    Bench->Select(settle);
    ASSERT_TRUE(Undo());
    EXPECT_EQ(Bench->Selected(), settle);
    Bench->DeleteSelected();
    EXPECT_FALSE(HasStep("settle"));
    EXPECT_TRUE(HasStep("count"));

    ASSERT_TRUE(Undo());
    Bench->Select({ StepBox("count") });
    Bench->AddStep("Wait");
    ASSERT_TRUE(Undo());
    EXPECT_TRUE(Bench->Selected().empty()) << "what was added is gone, and nothing takes its place";
}

TEST_F(LogicWorkbenchTest, TheStateShownStaysTheSameWhenAnotherIsDeletedOrRestored)
{
    Bench->Select({ std::string(kResting) });
    Bench->DeleteSelected();
    ASSERT_TRUE(Undo());
    Bench->Enter(1);
    Bench->Select({ StepBox("count") });
    const std::uint64_t place = Bench->Place();
    Redo();
    EXPECT_EQ(Bench->Inside(), 0u) << "it is the first now";
    EXPECT_EQ(Bench->Selected(), std::vector<std::string>{ StepBox("count") });
    ASSERT_TRUE(Undo());
    EXPECT_EQ(Bench->Inside(), 1u);
    EXPECT_EQ(Bench->Place(), place) << "and it is seen from where it was";
}

TEST_F(LogicWorkbenchTest, WhatIsRenamedStaysSelectedAndShown)
{
    Bench->Enter(1);
    Bench->Select({ StepBox("settle") });
    Change([](JsonValue& data) {
        ASSERT_TRUE(RenameLogicGraphElement(data, { .List = kLogicFlowSteps, .Index = 2, .State = 1 }, "calm"));
        ASSERT_TRUE(RenameLogicGraphElement(data, { .List = "states", .Index = 1 }, "riding"));
    });
    EXPECT_EQ(Bench->Inside(), 1u);
    EXPECT_EQ(Bench->Selected(), std::vector<std::string>{ "$.data.states{riding}.steps{calm}" });
    ASSERT_TRUE(Undo());
    EXPECT_EQ(Bench->Selected(), std::vector<std::string>{ StepBox("settle") });
}

TEST_F(LogicWorkbenchTest, AWireLetGoOnTheGroundIsForgottenOnceNoStepIsChosenForIt)
{
    const MapConnect dropped{ .From = StepBox("branch"), .Outlet = "then", .To = std::nullopt, .At = Vec2d(500.0f, 80.0f) };
    Bench->Enter(1);
    const auto forgets = [&](const std::function<void()>& meanwhile) {
        ASSERT_TRUE(Bench->Take(dropped));
        meanwhile();
        Bench->AddStep("Wait");
        EXPECT_EQ(Said("branch", "then"), R"("arrive")");
        ASSERT_TRUE(Undo());
    };
    forgets([&] { Bench->WantNoStep(); });
    forgets([&] {
        Change([](JsonValue& data) {
            ASSERT_TRUE(DeleteLogicGraphElement(data, { .List = kLogicFlowSteps, .Index = 1, .State = 1 }));
        });
    });
}

TEST_F(LogicWorkbenchTest, AStepIsAddedOnTheWireSelected)
{
    Bench->Enter(1);
    Bench->Select({ StepBox("branch") + "#then" });
    Bench->AddStep("Wait");
    const std::optional<LogicGraphElement> added = Bench->SelectedElement();
    ASSERT_TRUE(added);
    const std::string key = FindLogicGraphElement(*Bench->Data(), *added)->Find("key")->AsString();
    EXPECT_EQ(Said("branch", "then"), std::format("\"{}\"", key));
    EXPECT_EQ(Said(key, "next"), R"("arrive")");
}

TEST_F(LogicWorkbenchTest, WhatDidAForEachIsNoLongerNamedOnceItIsDeleted)
{
    Bench->Enter(1);
    Bench->Select({ StepBox("open") });
    Bench->DeleteSelected();
    EXPECT_EQ(Said("each", "do"), "");
    EXPECT_FALSE(Wrong().empty()) << "it says it has nothing to do";
}

TEST_F(LogicWorkbenchTest, RevealingShowsTheRowAndMovesTheMapOnlyToAnotherState)
{
    Bench->Enter(1);
    const std::uint64_t place = Bench->Place();
    Bench->Reveal(StepPath("settle") + ".wait");
    EXPECT_EQ(Bench->Place(), place);
    EXPECT_EQ(Bench->Selected(), std::vector<std::string>{ StepBox("settle") });
    EXPECT_EQ(Bench->Focus(), StepPath("settle") + ".wait");
    Bench->Reveal("$.data.variables[0]");
    EXPECT_FALSE(Bench->Inside()) << "a variable is on the graph's own card";
    EXPECT_TRUE(Bench->Selected().empty());
    EXPECT_EQ(Bench->Focus(), "$.data.variables[0]");

    Bench->Reveal(StepPath("settle") + ".wait");
    Change([](JsonValue& data) {
        ASSERT_TRUE(DeleteLogicGraphElement(data, { .List = kLogicFlowSteps, .Index = 1, .State = 1 }));
    });
    EXPECT_EQ(Bench->Focus(), "") << "another step is at that place now";

    Project.WriteExpress();
    Open(kExpress);
    Bench->Reveal("$.data.states[1].steps[2].wait");
    EXPECT_EQ(Bench->Focus(), "$.data.states{moving}.steps{settle}.wait") << "as its sheet is keyed";
}

TEST_F(LogicWorkbenchTest, ADoubleClickFollowsAnExitAndNotAWire)
{
    Bench->Take(MapOpen{ "$.data.states{resting}.exits{called}" });
    EXPECT_EQ(Bench->Inside(), 1u);
    Bench->Take(MapOpen{ StepBox("settle") + "#next" });
    EXPECT_EQ(Bench->Inside(), 1u);
}

TEST_F(LogicWorkbenchTest, ADoubleClickOnAStepThatRunsAGraphOpensIt)
{
    Project.Write("graphs/trip.sdata", LogicGraphDocument(R"({ "states": [{ "key": "running",
        "steps": [{ "key": "begin", "on_enter": true, "next": "ride" },
                  { "key": "ride", "graph": { "data": "asset://graphs/lift.sdata" } }] }] })"));
    Project.Discover();
    Open("asset://graphs/trip.sdata");
    Bench->Take(MapOpen{ "$.data.states{running}.steps{begin}" });
    EXPECT_EQ(Bench->Graph()->VirtualPath(), "asset://graphs/trip.sdata");
    Bench->Take(MapOpen{ "$.data.states{running}.steps{ride}" });
    EXPECT_EQ(Bench->Graph()->VirtualPath(), kLift);
}

TEST_F(LogicWorkbenchTest, AnElementItsKeyDoesNotTellIsCalledByItsPlace)
{
    Change([](JsonValue& data) {
        JsonValue::Array& steps = data.Find("states")->AsArray()[1].Find("steps")->AsArray();
        *steps[2].Find("key") = JsonValue(std::string("count"));
    });
    Bench->Enter(1);
    std::set<std::string> keys;
    for (const MapBox& box : Bench->Map().Map.Boxes)
        EXPECT_TRUE(keys.insert(box.Key).second) << box.Key;
    const std::string second = "$.data.states[1].steps[2]";
    EXPECT_NE(BoxAt(second), nullptr);

    Bench->Select({ second });
    Bench->Take(MapMove{ { { second, Vec2d(10.0f, 20.0f) } } });
    EXPECT_EQ(Bench->Selected(), std::vector<std::string>{ second }) << "and not the first of that key";
    Change([](JsonValue& data) {
        JsonValue::Array& steps = data.Find("states")->AsArray()[1].Find("steps")->AsArray();
        *steps[2].Find("key") = JsonValue(std::string("count_again"));
    });
    EXPECT_EQ(Bench->Selected(), std::vector<std::string>{ StepBox("count_again") }) << "a key of its own at last";
}

TEST_F(LogicWorkbenchTest, AWireOfAListIsLetGoWhenItsPlaceMayBeAnothers)
{
    Bench->Enter(1);
    const std::string second = StepBox("race") + "#first_of.1.do";
    Bench->Select({ second });
    Bench->Take(MapMove{ { { StepBox("race"), Vec2d(10.0f, 20.0f) } } });
    EXPECT_EQ(Bench->Selected(), std::vector<std::string>{ second });
    Change([](JsonValue& data) {
        for (JsonValue& step : data.Find("states")->AsArray()[1].Find("steps")->AsArray())
            if (JsonValue* branches = step.Find("first_of"))
                branches->AsArray().push_back(branches->AsArray().front());
    });
    EXPECT_TRUE(Bench->Selected().empty());
}

TEST_F(LogicWorkbenchTest, ASheetsSubjectIsAnotherOnlyWhenSomethingElseIsShown)
{
    Bench->Enter(1);
    Bench->Select({ StepBox("settle") });
    const std::uint64_t subject = Bench->Subject();
    Bench->Take(MapMove{ { { StepBox("settle"), Vec2d(10.0f, 20.0f) } } });
    Bench->Select({ StepBox("settle") });
    EXPECT_EQ(Bench->Subject(), subject);
    Bench->Select({ StepBox("count") });
    EXPECT_NE(Bench->Subject(), subject);
    const std::uint64_t count = Bench->Subject();
    Project.WriteExpress();
    Open(kExpress);
    (void)Bench->Selected();
    EXPECT_NE(Bench->Subject(), count) << "another graph";
}

TEST_F(LogicWorkbenchTest, AProblemIsOnTheBoxItIsAboutAndShownFromTheList)
{
    Bench->Enter(1);
    Bench->Select({});
    Bench->AddStep("Wait");
    const std::string added = Bench->Selected().front();
    ASSERT_NE(BoxAt(added), nullptr);
    EXPECT_EQ(BoxAt(added)->Tone, MapTone::Failed) << "nothing leads to it";
    const std::vector<DataValidationError> wrong = Wrong();
    ASSERT_EQ(wrong.size(), 1u);
    const std::optional<LogicGraphElement> selected = Bench->SelectedElement();
    ASSERT_TRUE(selected);
    EXPECT_EQ(wrong.front().Path, std::format("$.data.states[1].steps[{}]", selected->Index));
    Bench->Leave();
    EXPECT_EQ(BoxAt(kMoving)->Tone, MapTone::Failed) << "and on the state it is in";
    Bench->Reveal(wrong.front().Path);
    EXPECT_EQ(Bench->Inside(), 1u);
    EXPECT_EQ(Bench->Selected(), std::vector<std::string>{ added });
}

TEST_F(LogicWorkbenchTest, AWaitForWhatCanBeMissedIsAdvisedOnOnceItsQueryIsKnown)
{
    const std::vector<DataValidationError> advice = AdviseOnLogicGraph(*Bench->Data(), Bench->Outline()->Names());
    ASSERT_EQ(advice.size(), 1u) << "the one step that waits for an event";
    EXPECT_EQ(advice.front().Path, StepPath("listen"));
    Bench->Enter(1);
    EXPECT_EQ(BoxAt(StepBox("listen"))->Tone, MapTone::Warned);
    ASSERT_EQ(Bench->Advice().size(), 1u);
    EXPECT_EQ(Bench->Advice().front().Severity, ProblemSeverity::Info);
    EXPECT_EQ(Bench->Advice().front().Location, StepPath("listen"));
}

TEST_F(LogicWorkbenchTest, EveryOpenGraphIsAdvisedOnWhicheverIsShown)
{
    Project.WriteExpress();
    Open(kExpress);
    const std::vector<Problem> advice = Bench->Advice();
    ASSERT_EQ(advice.size(), 2u);
    EXPECT_FALSE(advice[0].Document == advice[1].Document);
}

TEST_F(LogicWorkbenchTest, ACardIsOfWhatWasSelectedUntilThatIsGone)
{
    Bench->Enter(1);
    Bench->AddStep("Wait");
    ASSERT_EQ(Bench->Selected().size(), 1u);
    const std::uint64_t added = Bench->Subject();
    const std::size_t index = Bench->SelectedElement()->Index;
    Change([&](JsonValue& data) {
        SetMember(data.Find("states")->AsArray()[1].Find("steps")->AsArray()[index], "wait", JsonValue(7.0));
    });
    ASSERT_EQ(Bench->Selected().size(), 1u);
    EXPECT_EQ(Bench->Subject(), added) << "it says something else now, and is the same step";
    ASSERT_TRUE(Undo());
    ASSERT_TRUE(Undo());
    EXPECT_TRUE(Bench->Selected().empty());
    EXPECT_NE(Bench->Subject(), added);
}

TEST_F(LogicWorkbenchTest, TheCardOfTheSecondOfAKeyIsNotTheFirstOnes)
{
    Project.WriteExpress();
    Open(kExpress);
    Change([](JsonValue& data) {
        JsonValue::Array& steps = data.Find("states")->AsArray()[1].Find("steps")->AsArray();
        *steps[2].Find("key") = JsonValue(std::string("count"));
    });
    Bench->Enter(1);
    Bench->Select({ StepBox("start") });
    EXPECT_EQ(Bench->ShownPath(), "$.data.states{moving}.steps{start}");
    Bench->Select({ "$.data.states[1].steps[2]" });
    EXPECT_EQ(Bench->ShownPath(), "$.data.states[1].steps[2]");
}

TEST_F(LogicWorkbenchTest, AnOptionThatAsksForNothingSaysNothingOfIt)
{
    const auto label = [&] { return BoxAt(StepBox("pick"))->Outlets.front().Label; };
    const auto ask = [&](std::string_view when) {
        Change([&](JsonValue& data) {
            for (JsonValue& step : data.Find("states")->AsArray()[1].Find("steps")->AsArray())
                if (JsonValue* options = step.Find("options"))
                    SetMember(options->AsArray().front(), "when", *JsonParse(when));
        });
    };
    Bench->Enter(1);
    const std::string plain = label();
    ask("[]");
    EXPECT_EQ(label(), plain);
    ask(R"([{ "gone": { "slot": "car" } }])");
    EXPECT_EQ(label(), plain + ", if car is gone");
}

TEST_F(LogicWorkbenchTest, NoQueryIsAdvisedForWhatIsHeardAnywhereOrHasNone)
{
    const auto listens = [&](const std::function<void(JsonValue& step)>& change) {
        Change([&](JsonValue& data) {
            for (JsonValue& step : data.Find("states")->AsArray()[1].Find("steps")->AsArray())
                if (step.Find("wait_for") != nullptr)
                    change(step);
        });
        EXPECT_TRUE(Bench->Advice().empty()) << Bench->Advice().front().Message;
    };
    listens([](JsonValue& step) {
        EraseMember(step, "at");
        SetMember(step, "anywhere", JsonValue(true));
    });
    Change([](JsonValue& data) {
        for (JsonValue& step : data.Find("states")->AsArray()[1].Find("steps")->AsArray())
            if (step.Find("wait_for") != nullptr)
                SetMember(step, "anywhere", JsonValue(false));
    });
    EXPECT_EQ(Bench->Advice().size(), 1u) << "it hears one thing after all";
    listens([](JsonValue& step) {
        EraseMember(step, "anywhere");
        SetMember(step, "wait_for", JsonValue(std::string("interact.use")));
    });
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
