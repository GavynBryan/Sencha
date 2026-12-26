// A recording of play opened in Kairo: what a graph had done by a moment, and the moving about in it.

#include "../support/LiftGraphContent.h"

#include "LogicWorkbench.h"
#include "actions/ActionCatalog.h"
#include "actions/ActionContext.h"
#include "map/BoxMap.h"
#include "properties/PropertyTree.h"
#include "replay/LogicReplayDesk.h"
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
        Did(10, lift, LogicGraphDid::BeganFlow, InMoving("steps{start}"));
        Did(10, lift, LogicGraphDid::RanStep, InMoving("steps{count}#next"));
        Did(10, lift, LogicGraphDid::BeganToWait, InMoving("steps{settle}"));
        Did(30, lift, LogicGraphDid::WentOn, InMoving("steps{settle}#next"));
        for (const double door : { 0.0, 1.0 })
            Did(30, lift, LogicGraphDid::HoldWaits, InMoving("steps{open}"), Each(door));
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
    EXPECT_EQ(ArrowOf(InMoving("steps{settle}#next")).Tone, MapTone::Quiet);

    At(30);
    EXPECT_EQ(NoteOn(InMoving("steps{settle}")).Text, "Done once");
    EXPECT_EQ(NoteOn(InMoving("steps{settle}")).Tone, MapTone::Live) << "it has just gone on";
    EXPECT_EQ(NoteOn(InMoving("steps{open}")).Text, "Waiting for 1, 2");
    At(31);
    EXPECT_EQ(NoteOn(InMoving("steps{open}")).Text, "Waiting for 2");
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
    EXPECT_EQ(page.Total, 18u);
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
    OpenIt(play);
    EXPECT_NE(Row("lost"), nullptr);
    EXPECT_NE(Row("cut_short"), nullptr);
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

    Do("logic.recording.close");
    EXPECT_EQ(Row("lost"), nullptr);
    EXPECT_TRUE(Desk->Facet().Clock.empty());
}
