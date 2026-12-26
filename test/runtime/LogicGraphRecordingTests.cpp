// A graph's history in a recording of play: what of the graph each record is about, as an editor keys it.

#include "RunningLogicGraphs.h"

#include <logic/graph/LogicGraphRecording.h>
#include <recording/PlayRecordingReader.h>
#include <recording/PlayRecordingWriter.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <vector>

namespace
{
using Lines = std::vector<std::string>;

PlayRecordingReader Recorded(LogicGraphSystem& graphs)
{
    PlayRecordingWriter writer(RunningLogicGraphs::kTick);
    graphs.WriteHistory(writer);
    PlayRecordingReader reader;
    reader.Read(writer.Take());
    EXPECT_EQ(reader.Problem(), "");
    EXPECT_EQ(reader.NotUnderstood(), 0u);
    return reader;
}

Lines DidIn(const PlayRecordingReader& recording, std::uint32_t lane)
{
    Lines lines;
    for (const PlayRecord& record : recording.Records())
        if (record.Lane == lane)
            lines.push_back(record.At.empty() ? record.Did : record.Did + " " + record.At);
    return lines;
}

constexpr std::string_view kWaits = R"({"states": [
    {"key": "calm", "steps": [{"key": "begin", "on_enter": true, "next": "pause"}, {"key": "pause", "wait": 0.1}],
     "exits": [{"key": "on", "on_event": "logic.signalled", "to": "fight"}]},
    {"key": "fight", "holds": [{"key": "lamp", "hold": "test.lamp", "arguments": {"target": {"port": "self"}}}]}]})";
} // namespace

TEST(LogicGraphRecording, EveryRecordSaysWhatOfTheGraphDidIt)
{
    RunningLogicGraphs world;
    const EntityId gate = world.Place(kWaits);
    world.Tick(3);
    (void)world.Signal(gate);
    world.Tick();
    const PlayRecordingReader recording = Recorded(*world.System);
    ASSERT_EQ(recording.Lanes().size(), 1u);
    EXPECT_EQ(recording.Lanes()[0].Kind, kLogicGraphLane);
    EXPECT_EQ(recording.Lanes()[0].Asset, "asset://graphs/placed_1.sdata");
    EXPECT_FALSE(recording.Lanes()[0].Within.has_value());
    EXPECT_EQ(DidIn(recording, 0),
              (Lines{ "started", "entered_state $.data.states{calm}", "began_flow $.data.states{calm}.steps{begin}#next",
                      "began_to_wait $.data.states{calm}.steps{pause}", "went_on $.data.states{calm}.steps{pause}#next",
                      "left_state $.data.states{calm}.exits{on}", "entered_state $.data.states{fight}",
                      "hold_taken $.data.states{fight}.holds{lamp}" }));
    for (const PlayRecord& record : recording.Records())
        EXPECT_TRUE(LogicGraphDidNamed(record.Did).has_value()) << record.Did;
}

TEST(LogicGraphRecording, AGraphAStepRunsIsALaneWithinItsOwn)
{
    RunningLogicGraphs world;
    ASSERT_EQ(world.Load("asset://graphs/inner.sdata",
                         R"({"states": [{"key": "one", "steps": [{"key": "begin", "on_enter": true, "next": "rest"},
                                                                 {"key": "rest", "wait": 5}]}]})"),
              "");
    const std::array doors{ world.Entities.CreateEntity(), world.Entities.CreateEntity() };
    (void)world.Place(R"({"slots": [{"key": "doors", "most": 4}], "states": [{"key": "only", "steps": [
        {"key": "begin", "on_enter": true, "next": "each"},
        {"key": "each", "for_each": "doors", "as": "one", "do": "inside"},
        {"key": "inside", "graph": {"data": "asset://graphs/inner.sdata"}}]}]})",
                      { SlotGiven("doors", { doors[0], doors[1] }) });
    world.Tick();
    const PlayRecordingReader recording = Recorded(*world.System);
    ASSERT_EQ(recording.Lanes().size(), 3u);
    for (std::uint32_t lane = 1; lane < 3; ++lane)
    {
        EXPECT_EQ(recording.Lanes()[lane].Asset, "asset://graphs/inner.sdata");
        EXPECT_EQ(recording.Lanes()[lane].Within, 0u);
        EXPECT_EQ(recording.Lanes()[lane].WithinAt, "$.data.states{only}.steps{inside}");
        EXPECT_EQ(std::ranges::count(DidIn(recording, lane), "began_to_wait $.data.states{one}.steps{rest}"), 1);
    }
    EXPECT_NE(recording.Lanes()[1].Label, recording.Lanes()[2].Label);

    // Which of the list each of the outer steps ran for.
    Lines places;
    for (const PlayRecord& record : recording.Records())
        if (record.Lane == 0 && record.At.starts_with("$.data.states{only}.steps{inside}"))
            for (const auto& [name, value] : record.More)
                if (name == LogicGraphRecordMember::kEach)
                    places.push_back(std::format("{}", value.AsArray().front().AsNumber()));
    std::ranges::sort(places);
    places.erase(std::ranges::unique(places).begin(), places.end());
    EXPECT_EQ(places, (Lines{ "0", "1" }));
}

TEST(LogicGraphRecording, AnEditIsToldInTheLaneOfEachGraphThatGoesOn)
{
    RunningLogicGraphs world;
    ASSERT_EQ(world.Load("asset://graphs/inner.sdata",
                         R"({"states": [{"key": "one", "steps": [{"key": "begin", "on_enter": true, "next": "rest"},
                                                                 {"key": "rest", "wait": 5}]}]})"),
              "");
    const auto outer = [](int seconds) {
        return std::format(R"({{"states": [{{"key": "only", "steps": [{{"key": "begin", "on_enter": true, "next": "inside"}},
            {{"key": "inside", "graph": {{"data": "asset://graphs/inner.sdata"}}, "next": "after"}},
            {{"key": "after", "wait": {}}}]}}]}})", seconds);
    };
    ASSERT_EQ(world.Load("asset://graphs/outer.sdata", outer(1)), "");
    (void)world.PlaceLoaded("asset://graphs/outer.sdata");
    world.Tick(2);
    ASSERT_EQ(world.Load("asset://graphs/outer.sdata", outer(2)), "");
    world.Tick();
    const PlayRecordingReader recording = Recorded(*world.System);
    ASSERT_EQ(recording.Lanes().size(), 2u);
    for (std::uint32_t lane = 0; lane < 2; ++lane)
        EXPECT_EQ(std::ranges::count(DidIn(recording, lane), "came_back"), 1) << lane;
    EXPECT_EQ(std::ranges::count(DidIn(recording, 1), "stopped"), 0);

    // The step that ran it is gone.
    ASSERT_EQ(world.Load("asset://graphs/outer.sdata",
                         R"({"states": [{"key": "only", "steps": [{"key": "begin", "on_enter": true, "next": "after"},
                                                                  {"key": "after", "wait": 1}]}]})"),
              "");
    world.Tick();
    EXPECT_EQ(DidIn(Recorded(*world.System), 1).back(), "stopped");
}

// Recording that starts long after the graphs did still says where they are.
TEST(LogicGraphRecording, OneBegunLateSaysWhereEveryGraphAlreadyIs)
{
    RunningLogicGraphs world;
    (void)world.Place(kWaits);
    world.Tick(3);
    const EntityId busy = world.Place(R"({"states": [
        {"key": "a", "exits": [{"key": "on", "on_event": "logic.signalled", "to": "b"}]},
        {"key": "b", "exits": [{"key": "back", "on_event": "logic.signalled", "to": "a"}]}]})");
    while (world.System->History().DroppedCount() < 64)
    {
        (void)world.Signal(busy);
        world.Tick();
    }
    const std::size_t dropped = world.System->History().DroppedCount();
    const PlayRecordingReader recording = Recorded(*world.System);
    EXPECT_EQ(world.System->History().DroppedCount(), dropped) << "a recording takes nothing from the history";
    EXPECT_EQ(Recorded(*world.System).Records().size(), recording.Records().size());
    EXPECT_GE(recording.Lost(), 64u);
    const auto calm = std::ranges::find_if(recording.Records(), [&](const PlayRecord& record) {
        return recording.Lanes()[record.Lane].Asset == "asset://graphs/placed_1.sdata";
    });
    ASSERT_NE(calm, recording.Records().end());
    EXPECT_EQ(calm->Did, "entered_state");
    EXPECT_EQ(calm->At, "$.data.states{calm}");
    EXPECT_TRUE(std::ranges::any_of(calm->More, [](const auto& member) {
        return member.first == LogicGraphRecordMember::kAlready;
    }));
}

TEST(LogicGraphRecording, OneBegunLateSaysWhichHoldsStandFailed)
{
    RunningLogicGraphs world;
    world.Lamps.Answer = VerbAdmission::Refused;
    const EntityId gate = world.Place(R"({"states": [{"key": "only", "holds": [
        {"key": "lamp", "hold": "test.lamp", "arguments": {"target": {"port": "self"}}}],
        "exits": [{"key": "on", "on_event": "logic.signalled", "when": [{"gone": {"port": "self"}}], "end": true}]}]})");
    while (world.System->History().DroppedCount() < 8)
    {
        (void)world.Signal(gate);
        world.Tick();
    }
    const PlayRecordingReader recording = Recorded(*world.System);
    const auto lamp = std::ranges::find(recording.Records(), "hold_failed", &PlayRecord::Did);
    ASSERT_NE(lamp, recording.Records().end());
    EXPECT_EQ(std::ranges::count(lamp->More, LogicGraphRecordMember::kFailed,
                                 [](const auto& member) { return std::string_view(member.first); }), 1);
}
