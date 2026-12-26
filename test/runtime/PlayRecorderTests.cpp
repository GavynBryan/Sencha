// Writing a recording of play to a file as play goes on.

#include "CapturedLog.h"

#include <app/PlayRecorder.h>
#include <app/PlayRecordingCommands.h>
#include <core/console/ConsoleService.h>
#include <core/io/FileBytes.h>
#include <core/logging/LoggingProvider.h>
#include <ecs/World.h>
#include <recording/PlayRecordingReader.h>
#include <recording/PlayRecordingSources.h>
#include <time/SimClock.h>

#include <gtest/gtest.h>

#include <filesystem>
#include <format>
#include <iterator>
#include <optional>
#include <random>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace
{
// Something that keeps a history: what is said to it.
struct Talker
{
    std::vector<std::string> Said;

    void WriteTo(PlayRecordingWriter& out)
    {
        std::uint64_t& seen = out.SeenOf("talker");
        for (; seen < Said.size(); ++seen)
            out.Add({ .Lane = out.Lane("talker", [] { return PlayLane{ .Kind = "talker", .Entity = "1:0", .Asset = {} }; }),
                      .Did = "said", .Says = Said[seen] });
    }
};

class PlayRecorderTest : public ::testing::Test
{
protected:
    PlayRecorderTest()
        : Root(fs::temp_directory_path() / std::format("sencha_play_recorder_{}", std::random_device{}()))
    {
        fs::create_directories(Root);
        Captured = &Logging.AddSink<CapturedLog>();
        PlayRecordingSourcesOf(Entities).Set(
            { .Kind = "talker", .Write = [this](World&, PlayRecordingWriter& out) { Talks.WriteTo(out); } });
        Recorder.emplace(PlayRecorder::Services{ .Entities = Entities, .Clock = Clock,
                                                 .Files = { .Directory = Root / "kept", .Name = "game", .MaxFiles = 2 } },
                         Logging.GetLogger<PlayRecorder>());
        RegisterPlayRecordingCommands(Console.Registry(), [this] { return Recorder ? &*Recorder : nullptr; });
        Recorder->RegisterLimit(Console.Registry());
        Console.AdvancePhase(ConsolePhase::SystemsRegistered);
    }
    ~PlayRecorderTest() override
    {
        Recorder.reset();
        std::error_code ignored;
        fs::remove_all(Root, ignored);
    }

    void RunFrames(int count)
    {
        for (int i = 0; i < count; ++i)
        {
            Clock.EndFixedTick();
            Recorder->WriteOn();
        }
    }

    PlayRecordingReader Read(const fs::path& file)
    {
        std::vector<std::byte> bytes;
        EXPECT_TRUE(ReadFileBytes(file, bytes)) << file;
        PlayRecordingReader reader;
        reader.Read(BytesAsText(bytes));
        EXPECT_EQ(reader.Problem(), "");
        return reader;
    }

    fs::path Root;
    World Entities;
    FixedSimulationLoop Clock{ 0.1 };
    LoggingProvider Logging;
    CapturedLog* Captured = nullptr;
    Talker Talks;
    ConsoleService Console;
    std::optional<PlayRecorder> Recorder;
};
} // namespace

TEST_F(PlayRecorderTest, EverythingThatHappensIsInTheFileAtTheEndOfItsFrame)
{
    const fs::path file = Root / "one.playrec";
    Talks.Said = { "before" };
    ASSERT_TRUE(Console.ExecuteLine(std::format("recording.start {}", file.string())).Succeeded());
    EXPECT_EQ(Read(file).Records().size(), 1u) << "what the history still held";
    Talks.Said.push_back("after");
    RunFrames(1);
    const PlayRecordingReader recording = Read(file);
    ASSERT_EQ(recording.Records().size(), 2u);
    EXPECT_EQ(recording.Records()[1].Says, "after");
    EXPECT_EQ(recording.TickSeconds(), 0.1);

    // Nothing more happens, and time still goes on in the file.
    RunFrames(25);
    EXPECT_GE(Read(file).LastTick(), 20u);

    Talks.Said.push_back("last");
    Recorder->Close();
    EXPECT_EQ(Read(file).Records().size(), 3u);
    EXPECT_TRUE(Recorder->File().empty());
}

TEST_F(PlayRecorderTest, OneThatCannotBeBegunLeavesTheOneBeingMade)
{
    const fs::path file = Root / "one.playrec";
    ASSERT_TRUE(Console.ExecuteLine(std::format("recording.start {}", file.string())).Succeeded());
    EXPECT_FALSE(
        Console.ExecuteLine(std::format("recording.start {}", (Root / "missing" / "two.playrec").string())).Succeeded());
    EXPECT_EQ(Recorder->File(), file);
    Talks.Said.push_back("still");
    RunFrames(1);
    EXPECT_EQ(Read(file).Records().size(), 1u);

    // The same file again is another recording.
    ASSERT_TRUE(Console.ExecuteLine(std::format("recording.start {}", file.string())).Succeeded());
    Talks.Said.push_back("again");
    RunFrames(1);
    EXPECT_EQ(Read(file).Records().size(), 2u);
}

TEST_F(PlayRecorderTest, ARecordingThatWouldGrowPastItsLimitStopsAndSaysSo)
{
    ASSERT_TRUE(Console.ExecuteLine("set recording.max_mb 1").Succeeded());
    const fs::path file = Root / "long.playrec";
    ASSERT_TRUE(Console.ExecuteLine(std::format("recording.start {}", file.string())).Succeeded());
    constexpr std::uintmax_t kLimit = 1024 * 1024;
    // Up to the limit's last byte.
    Talks.Said.push_back("x");
    RunFrames(1);
    const std::uintmax_t begun = fs::file_size(file);
    Talks.Said.push_back("x");
    RunFrames(1);
    const std::uintmax_t line = fs::file_size(file) - begun;
    Talks.Said.emplace_back(kLimit - fs::file_size(file) - line + 1, 'x');
    RunFrames(1);
    EXPECT_EQ(fs::file_size(file), kLimit);
    EXPECT_EQ(Recorder->File(), file);
    EXPECT_EQ(Read(file).CutShort(), "");

    Talks.Said.push_back("one more");
    RunFrames(1);
    EXPECT_TRUE(Recorder->File().empty());
    const PlayRecordingReader recording = Read(file);
    EXPECT_EQ(recording.Records().size(), 3u);
    EXPECT_NE(recording.CutShort().find("recording.max_mb"), std::string::npos);
    EXPECT_EQ(Captured->Count("recording.max_mb"), 1u);
    RunFrames(5);
    EXPECT_EQ(Captured->Count("recording.max_mb"), 1u);
}

TEST_F(PlayRecorderTest, WithoutANameItKeepsTheNewestOfItsFolder)
{
    fs::path last;
    for (int i = 0; i < 4; ++i)
    {
        ASSERT_TRUE(Console.ExecuteLine("recording.start").Succeeded());
        EXPECT_NE(Recorder->File(), last);
        last = Recorder->File();
        EXPECT_EQ(last.extension(), kPlayRecordingExtension);
    }
    ASSERT_TRUE(Console.ExecuteLine("recording.stop").Succeeded());
    EXPECT_TRUE(fs::exists(last));
    EXPECT_EQ(std::distance(fs::directory_iterator(Root / "kept"), fs::directory_iterator{}), 2);
    EXPECT_FALSE(Console.ExecuteLine("recording.stop").Succeeded()) << "nothing is being recorded";
}

TEST_F(PlayRecorderTest, SavingWritesWhatTheHistoriesHoldWhetherOrNotOneIsBeingMade)
{
    Talks.Said = { "one", "two" };
    const fs::path running = Root / "running.playrec";
    const fs::path saved = Root / "saved.playrec";
    ASSERT_TRUE(Console.ExecuteLine(std::format("recording.start {}", running.string())).Succeeded());
    ASSERT_TRUE(Console.ExecuteLine(std::format("recording.save {}", saved.string())).Succeeded());
    EXPECT_EQ(Read(saved).Records().size(), 2u);
    Talks.Said.push_back("three");
    RunFrames(1);
    EXPECT_EQ(Read(running).Records().size(), 3u);
    EXPECT_EQ(Read(saved).Records().size(), 2u);

    EXPECT_FALSE(Console.ExecuteLine(std::format("recording.save {}", (Root / "." / "running.playrec").string())).Succeeded());
    Talks.Said.push_back("four");
    RunFrames(1);
    EXPECT_EQ(Read(running).Records().size(), 4u) << "the one being made is left alone";
}

TEST_F(PlayRecorderTest, AFileThatCannotBeMadeIsRefusedWithWhy)
{
    const ConsoleResult refused =
        Console.ExecuteLine(std::format("recording.start {}", (Root / "nowhere" / "a.playrec").string()));
    ASSERT_FALSE(refused.Succeeded());
    ASSERT_FALSE(refused.Output.empty());
    EXPECT_NE(refused.Output.back().Text.find("nowhere"), std::string::npos);
    EXPECT_TRUE(Recorder->File().empty());
}

TEST_F(PlayRecorderTest, HowFarTimeHasComeIsSaidOnceASecondHoweverMuchHappens)
{
    const fs::path file = Root / "one.playrec";
    ASSERT_TRUE(Console.ExecuteLine(std::format("recording.start {}", file.string())).Succeeded());
    for (int frame = 0; frame < 25; ++frame)
    {
        Talks.Said.push_back("again");
        RunFrames(1);
    }
    ASSERT_TRUE(Console.ExecuteLine("recording.stop").Succeeded());
    std::vector<std::byte> bytes;
    ASSERT_TRUE(ReadFileBytes(file, bytes));
    const std::string_view text = BytesAsText(bytes);
    std::size_t said = 0;
    for (std::size_t at = text.find("reached"); at != std::string_view::npos; at = text.find("reached", at + 1))
        ++said;
    EXPECT_LE(said, 4u);
    EXPECT_EQ(Read(file).LastTick(), 25u) << "and as it ends";
}

TEST_F(PlayRecorderTest, OneWhoseHistoriesAreOverTheLimitStillSaysWhatItIs)
{
    ASSERT_TRUE(Console.ExecuteLine("set recording.max_mb 1").Succeeded());
    Talks.Said.emplace_back(2 * 1024 * 1024, 'x');
    const fs::path file = Root / "long.playrec";
    EXPECT_FALSE(Console.ExecuteLine(std::format("recording.start {}", file.string())).Succeeded());
    const PlayRecordingReader recording = Read(file);
    EXPECT_TRUE(recording.HasBegun());
    EXPECT_NE(recording.CutShort(), "");
}

TEST(PlayRecordingCommands, OneGivenBeforeThereIsARecorderWaitsForIt)
{
    ConsoleService console;
    int asked = 0;
    RegisterPlayRecordingCommands(console.Registry(), [&asked]() -> PlayRecorder* {
        ++asked;
        return nullptr;
    });
    ConsoleStartupScript script;
    script.Add({ .Args = { "recording.start" }, .Source = { .Description = "test" } });
    EXPECT_EQ(console.ExecuteStartupScript(script).Status, ConsoleStatus::Ok);
    EXPECT_EQ(asked, 0);
    EXPECT_FALSE(console.AdvancePhase(ConsolePhase::SystemsRegistered).Succeeded()) << "what came of it is answered";
    EXPECT_EQ(asked, 1);
}
