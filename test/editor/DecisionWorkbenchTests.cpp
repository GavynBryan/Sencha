// A decision profile looked at as a map: its states, its exits, and what is selected among them.

#include "DecisionProfileFixture.h"
#include "DecisionExplorers.h"
#include "DecisionWorkbench.h"
#include "data/DataDocument.h"
#include "data/FollowListElement.h"
#include "map/DecisionStateMap.h"

#include <algorithm>
#include <functional>
#include <memory>

namespace
{
constexpr std::string_view kCalm = "$.data.states[0]";
constexpr std::string_view kAngry = "$.data.states[1]";
constexpr std::string_view kCalmToAngry = "$.data.states[0].exits[0]";

struct DecisionWorkbenchTest : DecisionProfileFixture
{
    std::unique_ptr<DecisionWorkbench> Bench;

    void SetUp() override
    {
        DecisionProfileFixture::SetUp();
        Bench = std::make_unique<DecisionWorkbench>(Assets, Store, Vocabulary, std::vector{ Root });
        Open("brute");
    }

    void TearDown() override
    {
        Sources.DiscardAll();
        Bench.reset();
        DecisionProfileFixture::TearDown();
    }

    void Open(std::string_view name)
    {
        std::string error;
        ASSERT_NE(Bench->Documents.OpenOrFocus("asset://data/" + std::string(name) + ".sdata", error), nullptr) << error;
    }

    void Change(const std::function<void(JsonValue& data)>& change)
    {
        JsonValue data = *Bench->Data();
        change(data);
        ASSERT_TRUE(Bench->Documents.ApplyWhole(*Bench->Profile(), std::move(data), DataEdit::Step));
    }

    static JsonValue::Array& StatesIn(JsonValue& data) { return data.Find("states")->AsArray(); }

    const MapBox* BoxAt(std::string_view path)
    {
        const std::vector<MapBox>& boxes = Bench->Map().Map.Boxes;
        const auto found = std::ranges::find(boxes, path, &MapBox::Key);
        return found != boxes.end() ? &*found : nullptr;
    }

    const MapArrow* ArrowAt(std::string_view path)
    {
        const std::vector<MapArrow>& arrows = Bench->Map().Map.Arrows;
        const auto found = std::ranges::find(arrows, path, &MapArrow::Key);
        return found != arrows.end() ? &*found : nullptr;
    }

    static std::vector<std::string> NotesOf(const MapBox& box)
    {
        std::vector<std::string> notes;
        for (const MapNote& note : box.Notes)
            notes.push_back(note.Text);
        return notes;
    }

    using Paths = std::vector<std::string>;
};
} // namespace

TEST_F(DecisionWorkbenchTest, ABoxForEachStateSaysWhatItMayDoThere)
{
    ASSERT_EQ(Bench->Map().Map.Boxes.size(), 2u);
    ASSERT_NE(BoxAt(kCalm), nullptr);
    EXPECT_EQ(BoxAt(kCalm)->Title, "calm");
    EXPECT_EQ(NotesOf(*BoxAt(kCalm)), (Paths{ "It starts here", "wait" }));
    EXPECT_EQ(NotesOf(*BoxAt(kAngry)), (Paths{ "Stays at least 3 s", "throw", "flank", "leap" }));
}

TEST_F(DecisionWorkbenchTest, AnArrowForEachExitSaysWhenItIsTaken)
{
    const MapArrow* arrow = ArrowAt(kCalmToAngry);
    ASSERT_NE(arrow, nullptr);
    EXPECT_EQ(arrow->From, 0u);
    EXPECT_EQ(arrow->To, 1u);
    EXPECT_EQ(arrow->Label, "1: how far its target is \xE2\x89\xA4 10 m");
}

TEST_F(DecisionWorkbenchTest, EachWayOfTakingAnExitIsSaid)
{
    Open(WriteAgent(R"("states": [
        { "name": "a", "tactics": [ { "name": "rush", "tactic": "asset://data/wait.sdata" } ], "exits": [
            { "to": "b", "on": "done", "tactic": "rush", "interrupts": true,
              "when": [ { "query": "decision.sees_target", "require": { "expect": false } },
                        { "query": "decision.has_target", "require": { "expect": true } } ] },
            { "to": "b", "on": "nothing_possible" } ] },
        { "name": "b", "tactics": [], "exits": [ { "to": "a", "on": "done" } ] } ])"));
    EXPECT_EQ(ArrowAt("$.data.states[0].exits[0]")->Label,
              "1: when rush is done, not (it sees its target) and it has a target, whatever it is doing");
    EXPECT_EQ(ArrowAt("$.data.states[0].exits[1]")->Label, "2: with nothing possible");
    EXPECT_EQ(ArrowAt("$.data.states[1].exits[0]")->Label, "1: when done");
    EXPECT_EQ(NotesOf(*BoxAt("$.data.states[1]")), Paths{ "Does nothing" });
}

TEST_F(DecisionWorkbenchTest, WhatEveryStateHasLeavesOneBox)
{
    Open(WriteAgent(R"("states": [
        { "name": "a", "tactics": [], "exits": [ { "to": "b", "on": "nothing_possible" } ] },
        { "name": "b", "tactics": [] }, { "name": "hurt", "tactics": [] } ],
        "from_any_state": [ { "to": "hurt", "when": [ { "query": "decision.has_target", "require": { "expect": false } } ] } ])"));
    ASSERT_EQ(Bench->Map().Map.Boxes.size(), 4u);
    EXPECT_EQ(Bench->Map().Map.Boxes.back().Title, "From any state");
    ASSERT_EQ(Bench->Map().Map.Arrows.size(), 2u) << "not one from every state";
    EXPECT_EQ(ArrowAt("$.data.from_any_state[0]")->From, 3u);
    EXPECT_EQ(ArrowAt("$.data.from_any_state[0]")->To, 2u);
    Bench->Select({ "$.data.from_any_state" });
    EXPECT_EQ(Bench->ShownPath(), "$.data.from_any_state");
}

TEST_F(DecisionWorkbenchTest, AnUnfinishedProfileIsStillDrawnWithWhatIsWrong)
{
    Change([](JsonValue& data) {
        JsonValue::Object& calm = StatesIn(data)[0].AsObject();
        std::erase_if(calm, [](const auto& member) { return member.first == "name"; });
        StatesIn(data)[1].Find("exits")->AsArray()[0].AsObject().clear();
    });
    ASSERT_EQ(Bench->Map().Map.Boxes.size(), 2u);
    EXPECT_EQ(BoxAt(kCalm)->Title, "\xE2\x80\xA6");
    EXPECT_EQ(BoxAt(kCalm)->Tone, MapTone::Failed);
    EXPECT_EQ(BoxAt(kAngry)->Tone, MapTone::Failed);
    EXPECT_EQ(Bench->Map().Map.Arrows.size(), 1u) << "one leads nowhere";
}

TEST_F(DecisionWorkbenchTest, AnExitToAStateThereIsNotIsSaidOnTheBoxItLeaves)
{
    Change([](JsonValue& data) { *StatesIn(data)[1].Find("name") = JsonValue("furious"); });
    EXPECT_EQ(Bench->Map().Map.Arrows.size(), 1u);
    EXPECT_EQ(BoxAt(kCalm)->Tone, MapTone::Failed);
    EXPECT_EQ(NotesOf(*BoxAt(kCalm)).at(2), "1: leads to \"angry\", which is");
    EXPECT_NE(BoxAt(kAngry)->Tone, MapTone::Failed);
}

TEST_F(DecisionWorkbenchTest, AProblemIsSaidOnTheBoxItIsInHoweverThatIsReached)
{
    Write("slow.sdata", R"({ "type": "test.agent", "version": 1, "extends": "asset://data/brute.sdata", "data": {
        "states": { "angry": { "stay_at_least": "a while" } } } })");
    Scan();
    Open("slow");
    ASSERT_FALSE(Bench->Profile()->ValidationErrors().empty());
    ASSERT_EQ(Bench->Map().Map.Boxes.size(), 2u);
    EXPECT_EQ(BoxAt(kAngry)->Tone, MapTone::Failed) << "told by its name there";
    EXPECT_NE(BoxAt(kCalm)->Tone, MapTone::Failed);

    Open(WriteAgent(R"("states": [ { "name": "a", "tactics": [] }, { "name": "b", "tactics": [] } ],
        "from_any_state": [ { "to": "b", "interrupts": "often" } ])"));
    ASSERT_NE(BoxAt("$.data.from_any_state"), nullptr);
    EXPECT_EQ(BoxAt("$.data.from_any_state")->Tone, MapTone::Failed);
    EXPECT_EQ(NotesOf(*BoxAt("$.data.from_any_state")), Paths{ "1 problem inside" });
}

TEST_F(DecisionWorkbenchTest, ATacticWithoutANameHasARowAllTheSame)
{
    Change([](JsonValue& data) { StatesIn(data)[0].Find("tactics")->AsArray()[0].AsObject().clear(); });
    EXPECT_EQ(NotesOf(*BoxAt(kCalm)).at(1), "\xE2\x80\xA6");
}

TEST_F(DecisionWorkbenchTest, AProfileOfOneListOfTacticsHasNoMap)
{
    Open(WriteAgent(R"("tactics": [ { "name": "wait", "tactic": "asset://data/wait.sdata" } ])"));
    EXPECT_TRUE(Bench->Map().Map.Boxes.empty());
    EXPECT_TRUE(Bench->ShownPath().empty());
}

TEST_F(DecisionWorkbenchTest, AClickSelectsAndScopesTheSheet)
{
    EXPECT_TRUE(Bench->ShownPath().empty());
    EXPECT_EQ(Bench->Take(MapSelect{ .Boxes = { std::string(kAngry) }, .Arrows = {} }), "");
    EXPECT_EQ(Bench->ShownPath(), kAngry);
    EXPECT_EQ(Bench->SelectedState(), "angry");
    EXPECT_TRUE(BoxAt(kAngry)->Selected);

    (void)Bench->Take(MapSelect{ .Boxes = {}, .Arrows = { std::string(kCalmToAngry) }, .Toggles = true });
    EXPECT_EQ(Bench->Selected(), (Paths{ std::string(kAngry), std::string(kCalmToAngry) }));
    EXPECT_TRUE(Bench->ShownPath().empty()) << "a sheet is of one part";
    EXPECT_EQ(Bench->SelectedState(), "");

    (void)Bench->Take(MapSelect{ .Boxes = { std::string(kAngry) }, .Arrows = {}, .Toggles = true });
    EXPECT_EQ(Bench->ShownPath(), kCalmToAngry);
    EXPECT_EQ(Bench->SelectedState(), "") << "an exit is no state";
}

TEST_F(DecisionWorkbenchTest, TwoClicksOnAnArrowGoWhereItLeads)
{
    EXPECT_EQ(Bench->Take(MapOpen{ .Key = std::string(kCalmToAngry), .IsArrow = true }), kAngry);
    EXPECT_EQ(Bench->Selected(), Paths{ std::string(kAngry) });
    EXPECT_EQ(Bench->Take(MapOpen{ .Key = std::string(kAngry) }), "") << "a state has nothing to open";
}

TEST_F(DecisionWorkbenchTest, AProblemShowsThePartItIsIn)
{
    Bench->Reveal("$.data.states[1].tactics[2].name");
    EXPECT_EQ(Bench->Selected(), Paths{ std::string(kAngry) });
    EXPECT_EQ(Bench->Focus(), "$.data.states[1].tactics[2].name");
    Bench->Reveal("$.data.states{calm}.exits[0].when[0].query");
    EXPECT_EQ(Bench->Selected(), Paths{ std::string(kCalmToAngry) });
    EXPECT_EQ(Bench->Focus(), "$.data.states[0].exits[0].when[0].query");
    Bench->Reveal("$.data.hostile");
    EXPECT_TRUE(Bench->Selected().empty());
    EXPECT_EQ(Bench->Focus(), "$.data.hostile");
    Bench->Reveal(kAngry);
    EXPECT_EQ(Bench->Focus(), "");
}

TEST_F(DecisionWorkbenchTest, WhatIsSelectedStaysTheSamePartThroughEdits)
{
    Bench->Select({ std::string(kAngry) });
    Change([](JsonValue& data) { std::swap(StatesIn(data)[0], StatesIn(data)[1]); });
    EXPECT_EQ(Bench->Selected(), Paths{ std::string(kCalm) }) << "it is the first now";
    EXPECT_EQ(Bench->SelectedState(), "angry");
    Change([](JsonValue& data) { *StatesIn(data)[0].Find("name") = JsonValue("furious"); });
    EXPECT_EQ(Bench->SelectedState(), "furious");

    Bench->Select({ "$.data.states[0].exits[0]" });
    Change([](JsonValue& data) { *StatesIn(data)[0].Find("exits")->AsArray()[0].Find("to") = JsonValue("furious"); });
    EXPECT_EQ(Bench->ShownPath(), "$.data.states[0].exits[0]") << "one that is led elsewhere";
    Change([](JsonValue& data) {
        JsonValue::Array& exits = StatesIn(data)[0].Find("exits")->AsArray();
        exits.insert(exits.begin(), StatesIn(data)[1].Find("exits")->AsArray()[0]);
    });
    EXPECT_EQ(Bench->ShownPath(), "$.data.states[0].exits[1]") << "another came before it";
    Change([](JsonValue& data) { StatesIn(data).erase(StatesIn(data).begin()); });
    EXPECT_TRUE(Bench->Selected().empty());

    Bench->Documents.Store().StepDocument(Bench->Profile()->VirtualPath(), DocumentStep::Undo);
    EXPECT_EQ(Bench->Map().Map.Boxes.size(), 2u);
}

TEST_F(DecisionWorkbenchTest, AnotherProfileIsAnotherPlaceWithNothingSelected)
{
    Bench->Select({ std::string(kAngry) });
    const std::uint64_t place = Bench->Place();
    Change([](JsonValue& data) { *StatesIn(data)[0].Find("name") = JsonValue("bored"); });
    EXPECT_EQ(Bench->Place(), place);
    Open(WriteAgent(R"("states": [ { "name": "a", "tactics": [] }, { "name": "b", "tactics": [] } ])"));
    EXPECT_NE(Bench->Place(), place);
    EXPECT_TRUE(Bench->Selected().empty());
}

TEST_F(DecisionWorkbenchTest, TheMapIsMadeAgainOnlyWhenItChanges)
{
    const std::uint64_t first = Bench->Map().Revision;
    EXPECT_EQ(Bench->Map().Revision, first);
    Bench->Select({ std::string(kCalm) });
    EXPECT_NE(Bench->Map().Revision, first);
}

TEST_F(DecisionWorkbenchTest, AProfileThatInheritsIsScopedByTheNamesItsSheetUses)
{
    Write("bigger.sdata", R"({ "type": "test.agent", "version": 1, "extends": "asset://data/brute.sdata", "data": { "name": "bigger" } })");
    Scan();
    Open("bigger");
    ASSERT_EQ(Bench->Map().Map.Boxes.size(), 2u) << "the states it inherits";
    Bench->Select({ std::string(kAngry) });
    EXPECT_EQ(Bench->ShownPath(), "$.data.states{angry}");
    Bench->Reveal("$.data.states{angry}.exits[0].to");
    EXPECT_EQ(Bench->ShownPath(), "$.data.states{angry}.exits[0]");
    EXPECT_EQ(Bench->Focus(), "$.data.states{angry}.exits[0].to");

    Change([](JsonValue& data) { *StatesIn(data)[1].Find("name") = JsonValue("{angry}"); });
    Bench->Select({ std::string(kAngry) });
    EXPECT_EQ(Bench->ShownPath(), kAngry) << "a path has no way to write that name";
}

TEST_F(DecisionWorkbenchTest, TheProjectsProfilesAreListedAndTheirPartsOutlined)
{
    ASSERT_EQ(Bench->Profiles().size(), 1u);
    EXPECT_EQ(Bench->Profiles().front().AssetPath, "asset://data/brute.sdata");
    const std::vector<OutlineNode> nodes = DecisionPartNodes(*Bench->Data(), Paths{ std::string(kCalmToAngry) });
    ASSERT_EQ(nodes.size(), 4u);
    EXPECT_EQ(nodes[0].Label, "calm");
    EXPECT_EQ(nodes[1].Label, "To angry");
    EXPECT_EQ(nodes[1].Depth, 1);
    EXPECT_TRUE(nodes[1].Current);
}

TEST_F(DecisionWorkbenchTest, TheMapMarksWhatAMomentComesTo)
{
    BoxMap map = Bench->Map().Map;
    MarkDecisionMoment(map, { .From = 0, .To = 1, .Taken = { { .State = 0, .Exit = 0 } }, .Does = "throw" });
    EXPECT_EQ(map.Boxes[0].Notes.front().Text, "It leaves here");
    EXPECT_EQ(map.Boxes[1].Notes.front().Text, "Here it does throw");
    EXPECT_EQ(map.Boxes[1].Notes.front().Tone, MapTone::Live);
    EXPECT_EQ(map.Arrows[0].Tone, MapTone::Live);
    EXPECT_EQ(map.Arrows[1].Tone, MapTone::Plain);
}

TEST(FollowListElement, GoesByNameAndElseByPlace)
{
    using Names = std::vector<std::string>;
    EXPECT_EQ(FollowListElement(Names{ "a", "b" }, Names{ "b", "a" }, 0), 1u);
    EXPECT_EQ(FollowListElement(Names{ "a", "b" }, Names{ "a", "c" }, 1), 1u) << "renamed";
    EXPECT_EQ(FollowListElement(Names{ "a", "b" }, Names{ "a" }, 1), std::nullopt) << "gone";
    EXPECT_EQ(FollowListElement(Names{ "", "" }, Names{ "", "" }, 1), 1u) << "unnamed, and nothing moved";
    EXPECT_EQ(FollowListElement(Names{ "", "" }, Names{ "", "", "" }, 1), std::nullopt) << "it cannot be told";
    EXPECT_EQ(FollowListElement(Names{ "a", "a" }, Names{ "b", "a" }, 0), 0u);
    EXPECT_EQ(FollowListElement(Names{ "a" }, Names{ "a" }, 3), std::nullopt);
}
