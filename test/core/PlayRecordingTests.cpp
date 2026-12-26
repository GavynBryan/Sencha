#include <recording/PlayRecordingReader.h>
#include <recording/PlayRecordingWriter.h>

#include <gtest/gtest.h>

#include <string>
#include <string_view>

namespace
{
constexpr std::string_view kBegins = R"({"type":"play.recording","version":1,"tick_seconds":0.5}
)";

PlayRecordingReader ReaderOf(std::string_view lines)
{
    PlayRecordingReader reader;
    reader.Read(kBegins);
    reader.Read(lines);
    return reader;
}

std::string ProblemOf(std::string_view text)
{
    PlayRecordingReader reader;
    reader.Read(text);
    return reader.Problem();
}
} // namespace

TEST(PlayRecording, ReadsBackWhatWasWritten)
{
    PlayRecordingWriter writer(0.5);
    const auto outer = [] { return PlayLane{ .Kind = "logic.graph", .Entity = "12:1", .Asset = "asset://a.sdata" }; };
    // Asked for from within: the lane it is in comes before it.
    const std::uint32_t inner = writer.Lane("inner", [&] {
        PlayLane lane{ .Kind = "logic.graph", .Entity = "12:1", .Asset = "asset://b.sdata", .Label = "wave" };
        lane.Within = writer.Lane("outer", outer);
        lane.WithinAt = "$.data.states{fight}";
        return lane;
    });
    writer.Add({ .Tick = 7, .Lane = inner, .Did = "ran_step", .At = "$.data.steps{one}", .Says = "one ran",
                 .More = { { "failed", JsonValue(true) } } });
    writer.AddLost("logic.graph", 0);
    writer.AddLost("logic.graph", 3);
    writer.Reach(6);
    writer.Reach(20);
    writer.CutShort("it was long");

    PlayRecordingReader reader;
    reader.Read(writer.Take());
    EXPECT_EQ(reader.Problem(), "");
    EXPECT_EQ(reader.TickSeconds(), 0.5);
    ASSERT_EQ(reader.Lanes().size(), 2u);
    EXPECT_EQ(reader.Lanes()[0].Asset, "asset://a.sdata");
    EXPECT_EQ(reader.Lanes()[1].Label, "wave");
    EXPECT_EQ(reader.Lanes()[1].Within, 0u);
    EXPECT_EQ(reader.Lanes()[1].WithinAt, "$.data.states{fight}");
    ASSERT_EQ(reader.Records().size(), 1u);
    const PlayRecord& record = reader.Records().front();
    EXPECT_EQ(record.Tick, 7u);
    EXPECT_EQ(record.Lane, 1u);
    EXPECT_EQ(record.Did, "ran_step");
    EXPECT_EQ(record.At, "$.data.steps{one}");
    EXPECT_EQ(DescribePlayRecord(record), "one ran");
    ASSERT_EQ(record.More.size(), 1u);
    EXPECT_EQ(record.More.front().first, "failed");
    EXPECT_EQ(reader.Lost(), 3u);
    EXPECT_EQ(reader.FirstTick(), 7u);
    EXPECT_EQ(reader.LastTick(), 20u);
    EXPECT_EQ(reader.CutShort(), "it was long");
    EXPECT_EQ(reader.NotUnderstood(), 0u);
}

TEST(PlayRecording, ALineNotYetWholeWaitsForTheRest)
{
    const std::string text = std::string(kBegins) + R"({"lane":0,"kind":"k"}
{"in":0,"tick":4,"did":"a"}
)";
    for (std::size_t cut = 0; cut <= text.size(); ++cut)
    {
        PlayRecordingReader reader;
        reader.Read(std::string_view(text).substr(0, cut));
        EXPECT_EQ(reader.Problem(), "") << cut;
        reader.Read(std::string_view(text).substr(cut));
        ASSERT_EQ(reader.Records().size(), 1u) << cut;
        EXPECT_EQ(reader.NotUnderstood(), 0u) << cut;
    }
}

TEST(PlayRecording, SaysWhyAFileIsNoRecordingItCanRead)
{
    EXPECT_NE(ProblemOf("hello\n").find("not a recording"), std::string::npos);
    EXPECT_NE(ProblemOf("{\"type\":\"animation.rig\",\"version\":1}\n").find("not a recording"), std::string::npos);
    EXPECT_NE(ProblemOf("{\"type\":\"play.recording\",\"version\":2,\"tick_seconds\":1}\n").find("version"),
              std::string::npos);
    EXPECT_NE(ProblemOf("{\"type\":\"play.recording\",\"version\":1}\n").find("how long a tick is"), std::string::npos);
}

// A later game writes more than this one knows of.
TEST(PlayRecording, KeepsWhatItDoesNotKnowAndCountsWhatItCannotUse)
{
    const PlayRecordingReader reader = ReaderOf(R"({"lane":0,"kind":"enemy","mood":"cross"}
{"in":0,"tick":4,"did":"weighed","places":[1,2],"best":{"score":0.5}}
{"in":3,"tick":4,"did":"weighed"}
{"in":0,"tick":-4,"did":"weighed"}
{"weather":"rain"}
not json
)");
    ASSERT_EQ(reader.Records().size(), 1u);
    EXPECT_EQ(DescribePlayRecord(reader.Records().front()), "places [1,2], best (score 0.5)");
    EXPECT_EQ(reader.NotUnderstood(), 4u);
}

TEST(PlayRecording, ARecordBeforeTheLastOfItsLaneIsNotUsed)
{
    const PlayRecordingReader reader = ReaderOf(R"({"lane":0,"kind":"k"}
{"lane":1,"kind":"k"}
{"in":0,"tick":9,"did":"a"}
{"in":0,"tick":8,"did":"a"}
{"in":1,"tick":3,"did":"a"}
{"in":0,"tick":9,"did":"a"}
)");
    EXPECT_EQ(reader.Records().size(), 3u);
    EXPECT_EQ(reader.NotUnderstood(), 1u);
}

TEST(PlayRecording, NoMoreIsReadThanThereIsRoomFor)
{
    PlayRecordingReader reader(3);
    reader.Read(kBegins);
    reader.Read(R"({"lane":0,"kind":"k"}
{"in":0,"tick":1,"did":"a"}
{"in":0,"tick":2,"did":"a"}
)");
    EXPECT_EQ(reader.CutShort(), "");
    reader.Read("{\"in\":0,\"tick\":3,\"did\":\"a\"}\n");
    EXPECT_EQ(reader.Records().size(), 2u);
    EXPECT_NE(reader.CutShort().find("3 things"), std::string::npos) << reader.CutShort();
}

TEST(PlayRecording, ALineTooLongIsPassedOverAndTheNextIsRead)
{
    PlayRecordingReader reader = ReaderOf("{\"lane\":0,\"kind\":\"k\"}\n");
    const std::string begins = R"({"in":0,"tick":1,"did":"a","says":")";
    const std::string longest = begins + std::string(kLongestPlayRecordingLine - begins.size() - 2, 'x') + "\"}";
    reader.Read(longest + "\n");
    EXPECT_EQ(reader.Records().size(), 1u);
    reader.Read("x");
    reader.Read(longest);
    reader.Read("\n{\"in\":0,\"tick\":2,\"did\":\"b\"}\r\n");
    EXPECT_EQ(reader.NotUnderstood(), 1u);
    ASSERT_EQ(reader.Records().size(), 2u);
    EXPECT_EQ(reader.Records()[1].Did, "b");
    EXPECT_NE(ProblemOf(std::string(kLongestPlayRecordingLine + 1, 'x') + "\n"), "");
}

// A client's clock is a guess at the server's.
TEST(PlayRecording, WhatALaneDidIsWrittenInOrderThoughTheClockIsPutBack)
{
    PlayRecordingWriter writer(0.5);
    const auto lane = [&](const char* key) {
        return writer.Lane(key, [] { return PlayLane{ .Kind = "k", .Entity = "1", .Asset = "a" }; });
    };
    for (const std::uint64_t tick : { 7u, 5u, 8u })
        writer.Add({ .Tick = tick, .Lane = lane("one"), .Did = "a" });
    writer.Add({ .Tick = 5, .Lane = lane("two"), .Did = "a" });
    PlayRecordingReader reader;
    reader.Read(writer.Take());
    ASSERT_EQ(reader.Records().size(), 4u);
    EXPECT_EQ(reader.Records()[1].Tick, 7u);
    EXPECT_EQ(reader.Records()[2].Tick, 8u);
    EXPECT_EQ(reader.Records()[3].Tick, 5u);
}
