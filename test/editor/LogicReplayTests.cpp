// A recording of play opened in Kairo: what a graph had done by a moment, and the moving about in it.

#include "../support/LiftGraphContent.h"

#include "LogicWorkbench.h"
#include "actions/ActionCatalog.h"
#include "actions/ActionContext.h"
#include "map/BoxMap.h"
#include "properties/PropertyTree.h"
#include "replay/LogicReplay.h"
#include "replay/LogicReplayDesk.h"
#include "replay/LogicReplayExplorers.h"
#include "replay/LogicReplayMarks.h"
#include "workspaces/ExplorerTable.h"
#include "workspaces/facets/SelectionFacet.h"

#include <logic/graph/LogicGraphRecording.h>
#include <recording/PlayRecordingWriter.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <format>
#include <fstream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace
{
constexpr std::string_view kResting = "$.data.states{resting}";
constexpr std::string_view kMoving = "$.data.states{moving}";
constexpr double kTick = 0.1;

std::string InMoving(std::string_view rest)
{
    return std::format("{}.{}", kMoving, rest);
}

// A recording written a tick at a time, as a game would.
class Play
{
public:
    explicit Play(std::filesystem::path file) : File(std::move(file)) { Flush(); }

    std::uint32_t Lane(std::string_view asset, std::string_view entity = "7:1", std::optional<std::uint32_t> within = {})
    {
        return Writer.Lane(std::format("{} {}", asset, entity), [&] {
            PlayLane lane{ .Kind = std::string(kLogicGraphLane), .Entity = std::string(entity),
                           .Asset = std::string(asset) };
            lane.Within = within;
            return lane;
        });
    }

    void Did(std::uint64_t tick, std::uint32_t lane, LogicGraphDid did, std::string_view at = {},
             JsonValue::Object more = {})
    {
        Writer.Add({ .Tick = tick, .Lane = lane, .Did = std::string(LogicGraphDidName(did)), .At = std::string(at),
                     .Says = std::format("{} {}", LogicGraphDidName(did), at), .More = std::move(more) });
    }

    // The lift is called at tick 10, counts, waits until 30, fails to open its second door, and rests again at 40.
    std::uint32_t LiftGoesOnce()
    {
        const std::uint32_t lift = Lane(kLift);
        Did(1, lift, LogicGraphDid::Started);
        Did(1, lift, LogicGraphDid::EnteredState, kResting);
        Did(10, lift, LogicGraphDid::LeftState, std::format("{}.exits{{called}}", kResting));
        Did(10, lift, LogicGraphDid::EnteredState, kMoving);
        Did(10, lift, LogicGraphDid::HoldTaken, InMoving("holds{shut}"));
        Did(10, lift, LogicGraphDid::BeganFlow, InMoving("steps{start}#next"));
        Did(10, lift, LogicGraphDid::RanStep, InMoving("steps{count}#next"));
        Did(10, lift, LogicGraphDid::BeganToWait, InMoving("steps{settle}"));
        Did(30, lift, LogicGraphDid::WentOn, InMoving("steps{settle}#next"));
        for (const double door : { 0.0, 1.0 })
        {
            Did(30, lift, LogicGraphDid::HoldWaits, InMoving("steps{open}"), Each(door));
            Did(30, lift, LogicGraphDid::WentOn, InMoving("steps{open}#next"), Each(door));
        }
        Did(31, lift, LogicGraphDid::HoldTaken, InMoving("steps{open}"), Each(0.0));
        JsonValue::Object failed = Each(1.0);
        failed.emplace_back(LogicGraphRecordMember::kFailed, JsonValue(true));
        Did(32, lift, LogicGraphDid::HoldFailed, InMoving("steps{open}"), failed);
        Did(40, lift, LogicGraphDid::RanStep, InMoving("steps{arrive}"));
        Did(40, lift, LogicGraphDid::HoldReleased, InMoving("steps{open}"), Each(0.0));
        Did(40, lift, LogicGraphDid::HoldReleased, InMoving("holds{shut}"));
        Did(40, lift, LogicGraphDid::EnteredState, kResting);
        Writer.Reach(60);
        Flush();
        return lift;
    }

    void Flush() { std::ofstream(File, std::ios::binary | std::ios::app) << Writer.Take(); }

    static JsonValue::Object Each(double place)
    {
        return { { std::string(LogicGraphRecordMember::kEach), JsonValue(JsonValue::Array{ JsonValue(place) }) } };
    }

    std::filesystem::path File;
    PlayRecordingWriter Writer{ kTick };
};

class LogicReplayTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        std::filesystem::create_directories(Folder);
        Bench = std::make_unique<LogicWorkbench>(Project.Readings, Project.Store,
                                                 std::vector<std::filesystem::path>{ Project.Root });
        Desk = std::make_unique<LogicReplayDesk>(LogicReplayDesk::Host{
            .Workbench = *Bench,
            .Prompts = Prompts,
            .Folder = Folder,
            .OpenGraph =
                [this](const std::string& asset) {
                    std::string error;
                    return Bench->Documents.OpenOrFocus(asset, error) != nullptr;
                },
            .Reveal = [this](std::string_view key) { Bench->Reveal(key); },
        });
        Desk->Offer(Catalog, Context, Explorers);
    }

    void TearDown() override
    {
        Desk.reset();
        Project.Sources.DiscardAll();
        Bench.reset();
    }

    void OpenIt(const Play& play)
    {
        std::string error;
        ASSERT_TRUE(Desk->Open(play.File, error)) << error;
        Desk->Advance(0.0);
    }

    void At(std::uint64_t tick)
    {
        Desk->Scrub(static_cast<double>(tick) * kTick, TimelineDrag::Move);
        Desk->Advance(0.0);
    }

    void Do(std::string_view action)
    {
        ASSERT_NE(Context.Find(action), nullptr) << action;
        ASSERT_TRUE(Context.Find(action)->TryInvoke()) << action;
        Desk->Advance(0.0);
    }

    double Now() { return Desk->Facet().Time; }

    BoxMap Marked()
    {
        BoxMap map = Bench->Map().Map;
        Desk->Mark(map);
        return map;
    }

    // The line a recording puts on the box `key`.
    MapNote NoteOn(std::string_view key)
    {
        const BoxMap map = Marked();
        const auto box = std::ranges::find(map.Boxes, key, &MapBox::Key);
        if (box == map.Boxes.end() || box->Notes.empty())
            return {};
        EXPECT_EQ(box->Tone, box->Notes.back().Tone);
        return box->Notes.back();
    }

    MapArrow ArrowOf(std::string_view key)
    {
        const BoxMap map = Marked();
        const auto arrow = std::ranges::find(map.Arrows, key, &MapArrow::Key);
        return arrow != map.Arrows.end() ? *arrow : MapArrow{};
    }

    const PropertyNode* Row(std::string_view key)
    {
        std::vector<PropertySection> sections;
        Desk->AppendSection(sections);
        Rows = !sections.empty() ? sections.front().Source->Nodes() : std::vector<PropertyNode>{};
        return FindProperty(Rows, key);
    }

    LiftGraphContent Project;
    std::filesystem::path Folder = Project.Root / "recordings";
    PromptQueue Prompts;
    ActionCatalog Catalog;
    ActionContext Context;
    ExplorerTable Explorers;
    std::unique_ptr<LogicWorkbench> Bench;
    std::unique_ptr<LogicReplayDesk> Desk;
    std::vector<PropertyNode> Rows;
};
} // namespace

TEST_F(LogicReplayTest, TheStatesSayWhichOneItWasInAndWhichWayItWent)
{
    Play play(Folder / "a.playrec");
    play.LiftGoesOnce();
    OpenIt(play);
    ASSERT_NE(Bench->Graph(), nullptr) << "with nothing open, the first graph that ran is opened";
    EXPECT_EQ(Bench->Graph()->VirtualPath(), kLift);

    At(5);
    EXPECT_EQ(NoteOn(kResting).Text, "Here since 0.10 s");
    EXPECT_EQ(NoteOn(kResting).Tone, MapTone::Live);
    EXPECT_EQ(NoteOn(kMoving).Text, "Not yet");
    const std::string called = std::format("{}.exits{{called}}", kResting);
    EXPECT_EQ(ArrowOf(called).Tone, MapTone::Quiet);

    At(20);
    EXPECT_EQ(NoteOn(kResting).Text, "Done once");
    EXPECT_EQ(NoteOn(kMoving).Text, "Here since 1.00 s");
    EXPECT_EQ(ArrowOf(called).Tone, MapTone::Live);
    EXPECT_TRUE(ArrowOf(called).Label.ends_with("\xC3\x97" "1")) << ArrowOf(called).Label;

    At(50);
    EXPECT_EQ(NoteOn(kResting).Text, "Here since 4.00 s");
    EXPECT_EQ(ArrowOf(called).Tone, MapTone::Plain);
    At(5);
    EXPECT_EQ(NoteOn(kMoving).Text, "Not yet") << "going back undoes it";
}

TEST_F(LogicReplayTest, InsideAStateEachStepSaysWhatItIsDoing)
{
    Play play(Folder / "a.playrec");
    play.LiftGoesOnce();
    OpenIt(play);
    At(20);
    Bench->Enter(1);
    EXPECT_EQ(NoteOn(InMoving("steps{settle}")).Text, "Waiting");
    EXPECT_EQ(NoteOn(InMoving("steps{count}")).Text, "Done once");
    EXPECT_EQ(NoteOn(InMoving("holds{shut}")).Text, "Held");
    EXPECT_EQ(NoteOn(InMoving("steps{both}")).Text, "Not yet");
    EXPECT_EQ(ArrowOf(InMoving("steps{count}#next")).Label, "\xC3\x97" "1");
    EXPECT_EQ(ArrowOf(InMoving("steps{start}#next")).Label, "\xC3\x97" "1");
    EXPECT_EQ(ArrowOf(InMoving("steps{settle}#next")).Tone, MapTone::Quiet);

    At(30);
    EXPECT_EQ(NoteOn(InMoving("steps{settle}")).Text, "Done once");
    EXPECT_EQ(NoteOn(InMoving("steps{settle}")).Tone, MapTone::Live) << "it has just gone on";
    EXPECT_EQ(NoteOn(InMoving("steps{open}")).Text, "Waiting to hold for 1, 2");
    At(31);
    EXPECT_EQ(NoteOn(InMoving("steps{open}")).Text, "Waiting to hold for 2");
    At(32);
    EXPECT_EQ(NoteOn(InMoving("steps{open}")).Text, "Held for 1");
    EXPECT_EQ(NoteOn(InMoving("steps{settle}")).Tone, MapTone::Plain);

    // One line each, so that no box moves as time does.
    const BoxMap plain = Bench->Map().Map;
    const BoxMap marked = Marked();
    ASSERT_EQ(plain.Boxes.size(), marked.Boxes.size());
    for (std::size_t i = 0; i < plain.Boxes.size(); ++i)
        EXPECT_EQ(marked.Boxes[i].Notes.size(), plain.Boxes[i].Notes.size() + 1);
}

// A flow goes on at once past a step that holds something, whatever came of it.
TEST_F(LogicReplayTest, AHoldThatFailedStaysFailedUntilItIsAskedForAgain)
{
    Play play(Folder / "a.playrec");
    const std::uint32_t lift = play.Lane(kLift);
    const JsonValue::Object failed{ { std::string(LogicGraphRecordMember::kFailed), JsonValue(true) } };
    play.Did(1, lift, LogicGraphDid::EnteredState, kMoving);
    play.Did(2, lift, LogicGraphDid::HoldFailed, InMoving("steps{open}"), failed);
    play.Did(2, lift, LogicGraphDid::WentOn, InMoving("steps{open}#failed"));
    play.Did(2, lift, LogicGraphDid::HoldFailed, InMoving("holds{shut}"), failed);
    play.Did(5, lift, LogicGraphDid::HoldReleased, InMoving("steps{open}"));
    play.Did(5, lift, LogicGraphDid::HoldReleased, InMoving("holds{shut}"));
    play.Did(9, lift, LogicGraphDid::HoldTaken, InMoving("holds{shut}"));
    play.Did(10, lift, LogicGraphDid::HoldReleased, InMoving("holds{shut}"));
    play.Flush();
    OpenIt(play);
    Bench->Enter(1);
    At(7);
    EXPECT_EQ(NoteOn(InMoving("steps{open}")).Text, "Failed at 0.20 s, once in all");
    EXPECT_EQ(NoteOn(InMoving("steps{open}")).Tone, MapTone::Failed);
    EXPECT_EQ(NoteOn(InMoving("holds{shut}")).Text, "Failed at 0.20 s, once in all");
    At(9);
    EXPECT_EQ(NoteOn(InMoving("holds{shut}")).Text, "Held");
    At(10);
    EXPECT_EQ(NoteOn(InMoving("holds{shut}")).Text, "Done 2 times, failed once");
}

TEST_F(LogicReplayTest, WhatStoodSoAlreadyIsNotSaidToHaveJustBegun)
{
    const JsonValue::Object already{ { std::string(LogicGraphRecordMember::kAlready), JsonValue(true) } };
    JsonValue::Object stillFailed = already;
    stillFailed.emplace_back(LogicGraphRecordMember::kFailed, JsonValue(true));
    Play play(Folder / "a.playrec");
    const std::uint32_t lift = play.Lane(kLift);
    // Recorded from the middle on, and edited at 50.
    play.Did(20, lift, LogicGraphDid::EnteredState, kResting, already);
    play.Did(30, lift, LogicGraphDid::EnteredState, kMoving);
    play.Did(30, lift, LogicGraphDid::HoldTaken, InMoving("holds{shut}"));
    play.Did(50, lift, LogicGraphDid::CameBack);
    play.Did(50, lift, LogicGraphDid::EnteredState, kMoving, already);
    play.Did(50, lift, LogicGraphDid::HoldTaken, InMoving("holds{shut}"), already);
    play.Did(50, lift, LogicGraphDid::HoldFailed, InMoving("steps{open}"), stillFailed);
    play.Did(55, lift, LogicGraphDid::HoldReleased, InMoving("holds{shut}"));
    play.Flush();
    OpenIt(play);
    At(25);
    EXPECT_EQ(NoteOn(kResting).Text, "Here since before 2.00 s");
    EXPECT_EQ(NoteOn(kMoving).Text, "Not yet");
    At(52);
    EXPECT_EQ(NoteOn(kMoving).Text, "Here since 3.00 s");
    EXPECT_EQ(Desk->Facet().Lanes[0].Spans.size(), 2u);
    Bench->Enter(1);
    EXPECT_EQ(NoteOn(InMoving("steps{open}")).Text, "Failed before 5.00 s, once in all");
    At(55);
    EXPECT_EQ(NoteOn(InMoving("holds{shut}")).Text, "Done once");
    EXPECT_TRUE(Desk->Facet().Marks.empty()) << "nobody knows when it failed";
}

// The history held its end, and then where it stands is told.
TEST_F(LogicReplayTest, AFailureToldAgainIsNoFurtherFailure)
{
    JsonValue::Object failed = Play::Each(0.0);
    failed.emplace_back(LogicGraphRecordMember::kFailed, JsonValue(true));
    JsonValue::Object told = failed;
    told.emplace_back(LogicGraphRecordMember::kAlready, JsonValue(true));
    JsonValue::Object other = Play::Each(1.0);
    other.emplace_back(LogicGraphRecordMember::kFailed, JsonValue(true));
    other.emplace_back(LogicGraphRecordMember::kAlready, JsonValue(true));
    Play play(Folder / "a.playrec");
    const std::uint32_t lift = play.Lane(kLift);
    play.Did(20, lift, LogicGraphDid::HoldFailed, InMoving("steps{open}"), failed);
    play.Did(40, lift, LogicGraphDid::EnteredState, kMoving,
             { { std::string(LogicGraphRecordMember::kAlready), JsonValue(true) } });
    play.Did(40, lift, LogicGraphDid::HoldFailed, InMoving("steps{open}"), told);
    play.Flush();
    OpenIt(play);
    Bench->Enter(1);
    EXPECT_EQ(NoteOn(InMoving("steps{open}")).Text, "Failed at 2.00 s, once in all");
    EXPECT_EQ(Desk->Facet().Marks.size(), 1u);
    Bench->Leave();
    At(30);
    EXPECT_EQ(NoteOn(kMoving).Text, "Not known yet") << "it was in it, and the recording does not say since when";

    play.Did(40, lift, LogicGraphDid::HoldFailed, InMoving("steps{open}"), other);
    play.Flush();
    At(40);
    Bench->Enter(1);
    EXPECT_EQ(NoteOn(InMoving("steps{open}")).Text, "Failed before 4.00 s, 2 times in all") << "one for another of a list is";
}

TEST_F(LogicReplayTest, ADragThatIsGivenUpGoesBackToWhereItWas)
{
    Play play(Folder / "a.playrec");
    play.LiftGoesOnce();
    OpenIt(play);
    Desk->Scrub(2.0, TimelineDrag::Begin);
    Desk->Scrub(3.0, TimelineDrag::Move);
    EXPECT_FALSE(Desk->Facet().Live);
    Desk->Scrub(3.0, TimelineDrag::Cancel);
    EXPECT_TRUE(Desk->Facet().Live);
    EXPECT_DOUBLE_EQ(Now(), 6.0);

    At(20);
    Do("timeline.play");
    Desk->Scrub(3.0, TimelineDrag::Begin);
    Desk->Scrub(3.0, TimelineDrag::Cancel);
    EXPECT_TRUE(Desk->Facet().Playing);
    EXPECT_DOUBLE_EQ(Now(), 2.0);
}

TEST_F(LogicReplayTest, WhoeverLooksIntoTheStateItIsInGoesWithIt)
{
    Play play(Folder / "a.playrec");
    play.LiftGoesOnce();
    OpenIt(play);
    At(20);
    Bench->Enter(1);
    At(45);
    EXPECT_EQ(Bench->Inside(), 0u);
    Bench->Enter(1);
    At(50);
    EXPECT_EQ(Bench->Inside(), 1u) << "looking into another state is left alone";
    Bench->Leave();
    At(20);
    EXPECT_FALSE(Bench->Inside().has_value());
}

// Both graphs have states of the same names.
TEST_F(LogicReplayTest, OpeningAnotherGraphTakesNobodyIntoAnotherOfItsStates)
{
    Project.WriteExpress();
    Play play(Folder / "a.playrec");
    play.LiftGoesOnce();
    play.Did(50, play.Lane(kExpress), LogicGraphDid::EnteredState, kMoving);
    play.Flush();
    OpenIt(play);
    std::string error;
    ASSERT_NE(Bench->Documents.OpenOrFocus(kExpress, error), nullptr) << error;
    Bench->Enter(0);
    Desk->Advance(0.0);
    EXPECT_EQ(Bench->Inside(), 0u);
}

TEST_F(LogicReplayTest, AnotherRecordingInTheSameFileIsShownFromItsEnd)
{
    Play play(Folder / "a.playrec");
    play.LiftGoesOnce();
    OpenIt(play);
    At(20);
    std::filesystem::remove(play.File);
    Play longer(play.File);
    const std::uint32_t lift = longer.Lane(kLift);
    for (std::uint64_t tick = 1; tick <= 200; ++tick)
        longer.Did(tick, lift, LogicGraphDid::EnteredState, kResting);
    longer.Flush();
    Desk->Advance(0.0);
    Desk->Advance(0.0);
    EXPECT_DOUBLE_EQ(Now(), 20.0);
    EXPECT_EQ(NoteOn(kResting).Text, "Here since 20.00 s");
    EXPECT_EQ(NoteOn(kMoving).Text, "Not yet");
    EXPECT_EQ(Explorers.Explore({ .Explorer = "logic_happened", .Count = 1 }).Total, 200u);
}

TEST_F(LogicReplayTest, ItFollowsAGameThatIsStillWriting)
{
    Play play(Folder / "a.playrec");
    const std::uint32_t lift = play.LiftGoesOnce();
    OpenIt(play);
    EXPECT_TRUE(Desk->Facet().Live);
    EXPECT_DOUBLE_EQ(Now(), 6.0);
    play.Did(70, lift, LogicGraphDid::EnteredState, kMoving);
    play.Flush();
    const std::uint64_t before = Desk->Revision();
    Desk->Advance(0.0);
    EXPECT_NE(Desk->Revision(), before);
    EXPECT_DOUBLE_EQ(Now(), 7.0);
    EXPECT_EQ(NoteOn(kMoving).Text, "Here since 7.00 s");

    At(20);
    play.Did(80, lift, LogicGraphDid::Ended);
    play.Flush();
    Desk->Advance(1.0);
    EXPECT_FALSE(Desk->Facet().Live);
    EXPECT_DOUBLE_EQ(Now(), 2.0) << "a moment gone back to stays";
    Do("timeline.live");
    EXPECT_EQ(NoteOn("end").Text, "Ended");
    EXPECT_EQ(NoteOn(kMoving).Text, "Done 2 times");
}

TEST_F(LogicReplayTest, ItPlaysAtItsOwnSpeedAndEndsAtTheEnd)
{
    Play play(Folder / "a.playrec");
    play.LiftGoesOnce();
    OpenIt(play);
    Do("timeline.restart");
    EXPECT_DOUBLE_EQ(Now(), 0.1);
    Do("timeline.play");
    Desk->Advance(1.0);
    EXPECT_DOUBLE_EQ(Now(), 1.1);
    Do("timeline.faster");
    Desk->Advance(0.55);
    EXPECT_DOUBLE_EQ(Now(), 2.2);
    EXPECT_TRUE(Desk->Facet().Playing);
    Desk->Advance(10.0);
    EXPECT_DOUBLE_EQ(Now(), 6.0);
    EXPECT_FALSE(Desk->Facet().Playing);
    EXPECT_TRUE(Desk->Facet().Live);
}

TEST_F(LogicReplayTest, StepsGoFromOneThingThatHappenedToTheNext)
{
    Play play(Folder / "a.playrec");
    play.LiftGoesOnce();
    OpenIt(play);
    Do("timeline.restart");
    for (const double expected : { 1.0, 3.0, 3.1, 3.2, 4.0, 6.0 })
    {
        Do("timeline.step_forward");
        EXPECT_NEAR(Now(), expected, 1e-9);
    }
    for (const double expected : { 4.0, 3.2, 3.1, 3.0, 1.0, 0.1, 0.1 })
    {
        Do("timeline.step_back");
        EXPECT_NEAR(Now(), expected, 1e-9);
    }
}

TEST_F(LogicReplayTest, TheClockShowsItsStatesAndWhereItFailed)
{
    Play play(Folder / "a.playrec");
    play.LiftGoesOnce();
    OpenIt(play);
    const WorkspaceTimelineFacet facet = Desk->Facet();
    ASSERT_EQ(facet.Lanes.size(), 1u);
    std::vector<std::string> states;
    for (const TimelineSpan& span : facet.Lanes[0].Spans)
        states.push_back(span.Label);
    EXPECT_EQ(states, (std::vector<std::string>{ "resting", "moving", "resting" }));
    ASSERT_EQ(facet.Marks.size(), 1u);
    Desk->Pick(facet.Marks[0].Key);
    EXPECT_NEAR(Now(), 3.2, 1e-9);
    Desk->Pick(facet.Lanes[0].Spans[1].Key);
    EXPECT_NEAR(Now(), 1.0, 1e-9);
}

TEST_F(LogicReplayTest, TheClockIsMadeAnewOnlyForWhatCouldBeToldApartWhileAGameWrites)
{
    Play play(Folder / "a.playrec");
    const std::uint32_t lift = play.Lane(kLift);
    play.Did(1, lift, LogicGraphDid::EnteredState, kResting);
    play.Did(40000, lift, LogicGraphDid::EnteredState, kMoving);
    play.Flush();
    OpenIt(play);
    ASSERT_EQ(Desk->Facet().Lanes[0].Spans.size(), 2u);
    play.Did(40001, lift, LogicGraphDid::EnteredState, kResting);
    play.Flush();
    Desk->Advance(0.01);
    EXPECT_EQ(Desk->Facet().Lanes[0].Spans.size(), 2u);
    EXPECT_EQ(Desk->Facet().Lanes[0].Spans.size(), 2u) << "however often it is asked for";
    EXPECT_NEAR(Desk->Facet().End, 4000.2, 1e-6) << "and its end is where the recording has come to";
    EXPECT_EQ(Desk->Facet().Lanes[0].Spans.back().Label, "moving");
    Desk->Advance(1.0);
    EXPECT_EQ(Desk->Facet().Lanes[0].Spans.back().Label, "2 states") << "once nothing more comes";
}

// The entity of a level loaded again has its name and another number.
TEST_F(LogicReplayTest, WhoeverFollowsAGameGoesOnWithALevelLoadedAgain)
{
    Play play(Folder / "a.playrec");
    const auto laneOf = [&](std::string_view key) {
        return play.Writer.Lane(std::string(key), [] {
            return PlayLane{ .Kind = std::string(kLogicGraphLane), .Entity = "Lift", .Asset = std::string(kLift) };
        });
    };
    play.Did(10, laneOf("first"), LogicGraphDid::EnteredState, kResting);
    play.Flush();
    OpenIt(play);
    play.Did(20, laneOf("again"), LogicGraphDid::EnteredState, kMoving);
    play.Flush();
    Desk->Advance(0.0);
    EXPECT_EQ(NoteOn(kMoving).Text, "Here since 2.00 s");

    Explorers.Choose("logic_recordings", "lane:0", ExplorerChoice::Pick, 0);
    Desk->Advance(0.0);
    EXPECT_EQ(NoteOn(kResting).Text, "Here since 1.00 s") << "one that is chosen stays";

    At(15);
    play.Did(30, laneOf("and again"), LogicGraphDid::EnteredState, kMoving);
    play.Flush();
    Desk->Advance(0.0);
    EXPECT_EQ(NoteOn(kResting).Text, "Here since 1.00 s") << "and so does whoever looks at an earlier moment";
    Do("timeline.live");
    Desk->Advance(0.0);
    EXPECT_EQ(NoteOn(kMoving).Text, "Here since 3.00 s") << "until they are back with the game";
}

TEST_F(LogicReplayTest, SeveralLinesChosenDoNotKeepAnyoneFromALevelLoadedAgain)
{
    Play play(Folder / "a.playrec");
    const auto laneOf = [&](std::string_view key) {
        return play.Writer.Lane(std::string(key), [] {
            return PlayLane{ .Kind = std::string(kLogicGraphLane), .Entity = "Lift", .Asset = std::string(kLift) };
        });
    };
    play.Did(10, laneOf("first"), LogicGraphDid::EnteredState, kResting);
    play.Flush();
    OpenIt(play);
    Explorers.Choose("logic_happened", "0", ExplorerChoice::Pick, 0);
    play.Did(20, laneOf("again"), LogicGraphDid::EnteredState, kMoving);
    play.Flush();
    Desk->Advance(0.0);

    Explorers.Choose("logic_happened", "0", ExplorerChoice::Pick, 0);
    Desk->Advance(0.0);
    EXPECT_EQ(NoteOn(kResting).Text, "Here since 1.00 s");

    Do("timeline.live");
    Desk->Advance(0.0);
    EXPECT_EQ(NoteOn(kMoving).Text, "Here since 2.00 s");
}

// Before the next frame has told the recording which graph is on show.
TEST_F(LogicReplayTest, ALineChosenAsAnotherGraphOpensBringsItsOwnGraphBack)
{
    Project.WriteExpress();
    Play play(Folder / "a.playrec");
    play.LiftGoesOnce();
    OpenIt(play);
    std::string error;
    ASSERT_NE(Bench->Documents.OpenOrFocus(kExpress, error), nullptr) << error;
    ASSERT_NE(Bench->Graph(), nullptr);
    ASSERT_EQ(Bench->Graph()->VirtualPath(), kExpress);

    Desk->GoToRecord(0);

    ASSERT_NE(Bench->Graph(), nullptr);
    EXPECT_EQ(Bench->Graph()->VirtualPath(), kLift);
}

// However long play went on, a deck is given no more than it can tell apart.
TEST_F(LogicReplayTest, TheClockOfALongPlayStaysSmall)
{
    Play play(Folder / "a.playrec");
    const std::uint32_t lift = play.Lane(kLift);
    for (std::uint64_t tick = 1; tick <= 50000; ++tick)
    {
        play.Did(tick, lift, LogicGraphDid::EnteredState, tick % 2 == 0 ? kResting : kMoving);
        play.Did(tick, lift, LogicGraphDid::RanStep, InMoving("steps{count}#next"),
                 { { std::string(LogicGraphRecordMember::kFailed), JsonValue(true) } });
    }
    play.Flush();
    OpenIt(play);
    for (int frame = 0; frame < 100 && Desk->Facet().End < 5000.0; ++frame)
        Desk->Advance(0.0);
    const WorkspaceTimelineFacet facet = Desk->Facet();
    EXPECT_GE(facet.End, 5000.0);
    EXPECT_LE(facet.Lanes[0].Spans.size(), 1000u);
    EXPECT_LE(facet.Marks.size(), 1000u);
    EXPECT_GE(facet.Lanes[0].Spans.size(), 100u);
}

TEST_F(LogicReplayTest, TheClockIsOfTheRecordingThatIsOpen)
{
    Play first(Folder / "a.playrec");
    first.LiftGoesOnce();
    Play second(Folder / "b.playrec");
    second.Did(60, second.Lane(kLift), LogicGraphDid::EnteredState, kMoving);
    second.Flush();
    OpenIt(first);
    EXPECT_EQ(Desk->Facet().Lanes[0].Spans.size(), 3u);
    OpenIt(second);
    EXPECT_EQ(Desk->Facet().Lanes[0].Spans.size(), 1u) << "though both end at the same tick";
}

TEST_F(LogicReplayTest, AGraphOpenedHereIsPlayedFromTheRunThatRanIt)
{
    Project.WriteExpress();
    Play play(Folder / "a.playrec");
    const std::uint32_t outer = play.LiftGoesOnce();
    const std::uint32_t apart = play.Lane(kExpress, "8:1");
    const std::uint32_t inner = play.Lane(kExpress, "7:1", outer);
    play.Did(50, apart, LogicGraphDid::EnteredState, kResting);
    play.Did(55, inner, LogicGraphDid::EnteredState, kMoving);
    play.Flush();
    OpenIt(play);
    std::string error;
    ASSERT_NE(Bench->Documents.OpenOrFocus(kExpress, error), nullptr) << error;
    Desk->Advance(0.0);
    EXPECT_EQ(NoteOn(kMoving).Text, "Here since 5.50 s") << "the one the lift ran, not the one apart from it";

    Explorers.Choose("logic_recordings", std::format("lane:{}", apart), ExplorerChoice::Pick, 0);
    Desk->Advance(0.0);
    EXPECT_EQ(NoteOn(kResting).Text, "Here since 5.00 s");
}

TEST_F(LogicReplayTest, GraphsRunFromOneAnotherAreListedWithinEachOtherHoweverDeep)
{
    Play play(Folder / "a.playrec");
    std::uint32_t last = play.Lane(kLift);
    const std::uint32_t between = play.Writer.Lane("ability", [&] {
        PlayLane lane{ .Kind = "ability", .Entity = "3:1", .Asset = "asset://abilities/hit.sdata" };
        lane.Within = last;
        return lane;
    });
    last = play.Lane(kExpress, "inner", between);
    constexpr int kDeep = 20000;
    for (int i = 0; i < kDeep; ++i)
        last = play.Lane(kExpress, std::format("deep {}", i), last);
    (void)play.Lane(kLift, "beside");
    play.Flush();
    OpenIt(play);
    for (int frame = 0; frame < 20; ++frame)
        Desk->Advance(0.0);
    LogicReplay replay;
    std::string error;
    ASSERT_TRUE(replay.Open(play.File, error)) << error;
    const std::vector<OutlineNode> nodes = LogicRecordingNodes(Folder, replay);
    ASSERT_EQ(nodes.size(), static_cast<std::size_t>(kDeep) + 4u);
    EXPECT_EQ(nodes[1].Depth, 1);
    EXPECT_EQ(nodes[2].Depth, 2) << "an ability between them is no graph, and hides none";
    EXPECT_EQ(nodes[nodes.size() - 2].Depth, kDeep + 2);
    EXPECT_EQ(nodes.back().Depth, 1);
}

// Made by hand, or by a program that writes them otherwise.
TEST_F(LogicReplayTest, ARecordThatNamesNoPartOrNamesOneOddlyDoesNoHarm)
{
    Play play(Folder / "a.playrec");
    const std::uint32_t lift = play.Lane(kLift);
    play.Did(1, lift, LogicGraphDid::EnteredState);
    play.Did(2, lift, LogicGraphDid::EnteredState, "}odd{");
    play.Did(9, lift, LogicGraphDid::EnteredState, "odd{er");
    play.Flush();
    OpenIt(play);
    const WorkspaceTimelineFacet facet = Desk->Facet();
    ASSERT_EQ(facet.Lanes[0].Spans.size(), 2u);
    EXPECT_EQ(facet.Lanes[0].Spans[0].Label, "}odd{");
}

TEST_F(LogicReplayTest, RecordingsAreListedNewestFirstWithWhatRanInTheOpenOne)
{
    Play older(Folder / "older.playrec");
    Play newer(Folder / "newer.playrec");
    std::ofstream(Folder / "notes.txt") << "not one";
    std::filesystem::last_write_time(older.File, std::filesystem::file_time_type::clock::now() - std::chrono::hours(1));
    newer.LiftGoesOnce();
    Do("logic.recording.latest");
    const ExplorerPage page = Explorers.Explore({ .Explorer = "logic_recordings", .Count = 10 });
    std::vector<std::string> labels;
    for (const ExplorerItem& item : page.Items)
        labels.push_back(item.Label);
    EXPECT_EQ(labels, (std::vector<std::string>{ "newer", "lift.sdata", "older" }));
    EXPECT_TRUE(page.Items[1].Current);
    EXPECT_FALSE(Prompts.Front() != nullptr);

    std::ofstream(Folder / "broken.playrec") << "nonsense\n";
    Explorers.Choose("logic_recordings", std::format("file:{}", (Folder / "broken.playrec").string()),
                     ExplorerChoice::Pick, 0);
    EXPECT_TRUE(Prompts.Front() != nullptr) << "it says why it did not open";
    EXPECT_EQ(Desk->Facet().Clock, "Recording") << "and the one that was open still is";
}

TEST_F(LogicReplayTest, WhatHappenedIsGoneToWithTheGraphAndThePartThatDidIt)
{
    Play play(Folder / "a.playrec");
    play.LiftGoesOnce();
    const std::uint32_t hit = play.Writer.Lane("hit", [] {
        return PlayLane{ .Kind = "ability", .Entity = "3:1", .Asset = "asset://abilities/hit.sdata" };
    });
    play.Writer.Add({ .Tick = 58, .Lane = hit, .Did = "refused", .Says = "Refused: no ammo" });
    play.Flush();
    OpenIt(play);
    ExplorerPage page = Explorers.Explore({ .Explorer = "logic_happened", .Count = 3 });
    EXPECT_EQ(page.Total, 20u);
    ASSERT_EQ(page.Items.size(), 3u);
    EXPECT_NE(page.Items[0].Label.find("no ammo"), std::string::npos) << "every kind, the latest first";
    Explorers.Choose("logic_happened", page.Items[0].Key, ExplorerChoice::Pick, 0);
    EXPECT_NEAR(Now(), 5.8, 1e-9);

    page = Explorers.Explore({ .Explorer = "logic_happened", .Filter = "HOLD_FAILED", .Count = 3 });
    ASSERT_EQ(page.Total, 1u);
    Explorers.Choose("logic_happened", page.Items[0].Key, ExplorerChoice::Pick, 0);
    Desk->Advance(0.0);
    EXPECT_NEAR(Now(), 3.2, 1e-9);
    EXPECT_EQ(Bench->Inside(), 1u);
    EXPECT_EQ(Bench->Selected(), (std::vector<std::string>{ InMoving("steps{open}") }));
}

// A step of the state that was left at that very moment.
TEST_F(LogicReplayTest, WhatWasGoneToStaysOnShowThoughTheGraphHasMovedOn)
{
    Play play(Folder / "a.playrec");
    play.LiftGoesOnce();
    OpenIt(play);
    At(20);
    const ExplorerPage page = Explorers.Explore({ .Explorer = "logic_happened", .Filter = "steps{arrive}", .Count = 1 });
    ASSERT_EQ(page.Total, 1u);
    Explorers.Choose("logic_happened", page.Items[0].Key, ExplorerChoice::Pick, 0);
    Desk->Advance(0.0);
    Desk->Advance(0.0);
    EXPECT_EQ(Bench->Inside(), 1u);
}

TEST_F(LogicReplayTest, TheCardSaysWhatTheSelectedPartDidAndWhatTheRecordingLacks)
{
    Play play(Folder / "a.playrec");
    const std::uint32_t lift = play.LiftGoesOnce();
    play.Did(59, lift, LogicGraphDid::RanStep, InMoving("steps{since_deleted}#next"));
    play.Writer.AddLost(kLogicGraphLane, 12);
    play.Writer.CutShort("it was long");
    play.Flush();
    std::ofstream(play.File, std::ios::app) << "{\"of_a_later_version\":1}\n";
    OpenIt(play);
    EXPECT_NE(Row("lost"), nullptr);
    EXPECT_NE(Row("cut_short"), nullptr);
    EXPECT_NE(Row("not_understood"), nullptr);
    ASSERT_NE(Row("gone"), nullptr);
    EXPECT_NE(Row("gone")->Value.find("1 "), std::string::npos) << Row("gone")->Value;

    Bench->Reveal(InMoving("steps{settle}"));
    const std::vector<PropertyNode> did = Row("did")->Children;
    ASSERT_EQ(did.size(), 2u);
    EXPECT_NE(did[0].Value.find("went_on"), std::string::npos);
    EXPECT_NE(did[1].Value.find("began_to_wait"), std::string::npos);
    std::vector<PropertySection> sections;
    Desk->AppendSection(sections);
    EXPECT_EQ(sections.front().Source->Act(did[1].Key, "go", ""), PropertyEditResult::Applied);
    EXPECT_NEAR(Now(), 1.0, 1e-9);
    Desk->Advance(0.0);
    EXPECT_EQ(Bench->Inside(), 1u);

    Do("logic.recording.close");
    EXPECT_EQ(Row("lost"), nullptr);
    EXPECT_TRUE(Desk->Facet().Clock.empty());
}
