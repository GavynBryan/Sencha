// A recording read from its file while a game is still writing it.

#include "recording/PlayRecordingFile.h"

#include <recording/PlayRecordingWriter.h>

#include <gtest/gtest.h>

#include <filesystem>
#include <format>
#include <fstream>
#include <random>
#include <string>

namespace
{
using Added = PlayRecordingFile::Added;

class PlayRecordingFileTest : public ::testing::Test
{
protected:
    void SetUp() override { std::filesystem::create_directories(Folder); }
    void TearDown() override { std::filesystem::remove_all(Folder); }

    void Write(std::string_view text, std::ios::openmode how = std::ios::app)
    {
        std::ofstream(Path, std::ios::binary | how) << text;
    }

    static std::string Recorded(std::uint64_t records, std::uint64_t first = 1)
    {
        PlayRecordingWriter writer(0.1);
        const std::uint32_t lane =
            writer.Lane("a", [] { return PlayLane{ .Kind = "logic.graph", .Entity = "1", .Asset = "asset://a" }; });
        for (std::uint64_t tick = first; tick < first + records; ++tick)
            writer.Add({ .Tick = tick, .Lane = lane, .Did = "ran_step", .At = "$.data.states{a}.steps{b}" });
        return writer.Take();
    }

    std::filesystem::path Folder =
        std::filesystem::temp_directory_path() / std::format("sencha_playrec_{}", std::random_device{}());
    std::filesystem::path Path = Folder / "a.playrec";
    PlayRecordingFile File;
    std::string Error;
};
} // namespace

TEST_F(PlayRecordingFileTest, ReadsOnWithWhatTheGameHasWrittenSince)
{
    const std::string whole = Recorded(3);
    const std::size_t inTheLastLine = whole.size() - 10;
    Write(std::string_view(whole).substr(0, inTheLastLine));
    ASSERT_TRUE(File.Open(Path, Error)) << Error;
    EXPECT_EQ(File.Recording().Records().size(), 2u);
    EXPECT_EQ(File.ReadOn(), Added::Nothing);
    Write(std::string_view(whole).substr(inTheLastLine));
    EXPECT_EQ(File.ReadOn(), Added::More);
    EXPECT_EQ(File.Recording().Records().size(), 3u);
}

TEST_F(PlayRecordingFileTest, StartsOverWhenAnotherIsWrittenInItsPlace)
{
    Write(Recorded(50));
    ASSERT_TRUE(File.Open(Path, Error)) << Error;
    Write(Recorded(2), std::ios::trunc);
    EXPECT_EQ(File.ReadOn(), Added::Another);
    EXPECT_EQ(File.Recording().Records().size(), 2u);
    Write(Recorded(70, 100), std::ios::trunc);
    EXPECT_EQ(File.ReadOn(), Added::Another) << "a longer one is told by what it holds";
    EXPECT_EQ(File.Recording().Records().size(), 70u);
    EXPECT_EQ(File.Recording().NotUnderstood(), 0u);
}

TEST_F(PlayRecordingFileTest, ALongOneIsReadOverSeveralFrames)
{
    constexpr std::uint64_t kRecords = 100000;
    Write(Recorded(kRecords));
    ASSERT_TRUE(File.Open(Path, Error)) << Error;
    EXPECT_LT(File.Recording().Records().size(), kRecords);
    int reads = 0;
    while (File.ReadOn() != Added::Nothing)
        ++reads;
    EXPECT_GE(reads, 1);
    EXPECT_EQ(File.Recording().Records().size(), kRecords);
    EXPECT_EQ(File.Recording().NotUnderstood(), 0u);
}

TEST_F(PlayRecordingFileTest, SaysWhyAFileIsNotOne)
{
    EXPECT_FALSE(File.Open(Folder / "missing.playrec", Error));
    EXPECT_NE(Error.find("missing.playrec"), std::string::npos) << Error;
    Write("{\"type\":\"something.else\",\"version\":1}\n");
    EXPECT_FALSE(File.Open(Path, Error));
    EXPECT_FALSE(Error.empty());
    EXPECT_FALSE(File.IsOpen());
    for (const std::string_view unfinished : { "", "{\"type\":\"play.rec" })
    {
        Write(unfinished, std::ios::trunc);
        Error.clear();
        EXPECT_FALSE(File.Open(Path, Error));
        EXPECT_NE(Error.find("a.playrec"), std::string::npos) << Error;
    }
}
