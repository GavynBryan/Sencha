#include <core/io/FileBytes.h>
#include <core/io/StagedFile.h>

#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace
{
    class FileBytes : public ::testing::Test
    {
    protected:
        void SetUp() override
        {
            Root = std::filesystem::temp_directory_path()
                / ("sencha_file_bytes_" + std::string(::testing::UnitTest::GetInstance()->current_test_info()->name()));
            std::filesystem::remove_all(Root);
            std::filesystem::create_directories(Root);
        }

        void TearDown() override { std::filesystem::remove_all(Root); }

        static std::string Read(const std::filesystem::path& path)
        {
            std::vector<std::byte> bytes;
            EXPECT_TRUE(ReadFileBytes(path, bytes));
            return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
        }

        std::filesystem::path Root;
    };
}

TEST_F(FileBytes, WhatIsWrittenReadsBack)
{
    const std::filesystem::path path = Root / "round_trip.bin";
    const std::vector<std::byte> bytes{ std::byte{ 1 }, std::byte{ 0 }, std::byte{ 255 } };
    ASSERT_TRUE(WriteFileBytes(path, bytes));
    std::vector<std::byte> read;
    ASSERT_TRUE(ReadFileBytes(path, read));
    EXPECT_EQ(read, bytes);
}

TEST_F(FileBytes, AWriteReplacesTheWholeFileAndLeavesNothingBesideIt)
{
    const std::filesystem::path path = Root / "settings.json";
    ASSERT_TRUE(WriteFileText(path, "a much longer first version"));
    ASSERT_TRUE(WriteFileText(path, "short"));
    EXPECT_EQ(Read(path), "short");
    EXPECT_EQ(std::distance(std::filesystem::directory_iterator(Root), std::filesystem::directory_iterator{}), 1);
}

TEST_F(FileBytes, AWriteThatCannotReplaceLeavesWhatWasThere)
{
    const std::filesystem::path path = Root / "save.bin";
    std::filesystem::create_directories(path);

    EXPECT_FALSE(WriteFileText(path, "lost"));
    EXPECT_TRUE(std::filesystem::is_directory(path)) << "the replace removed what it could not replace";
    EXPECT_EQ(std::distance(std::filesystem::directory_iterator(Root), std::filesystem::directory_iterator{}), 1)
        << "the staged file was left beside it";
}

TEST_F(FileBytes, AWriteThatCannotStartLeavesNothing)
{
    EXPECT_FALSE(WriteFileText(Root / "missing" / "save.bin", "lost"));
    EXPECT_EQ(std::distance(std::filesystem::directory_iterator(Root), std::filesystem::directory_iterator{}), 0);
}

TEST_F(FileBytes, AWriteCanMakeTheFoldersItNeeds)
{
    const std::filesystem::path path = Root / "missing" / "deeper" / "settings.json";
    ASSERT_TRUE(WriteFileTextMakingFolders(path, "saved"));
    EXPECT_EQ(Read(path), "saved");
    EXPECT_FALSE(WriteFileTextMakingFolders(path / "below a file" / "settings.json", "lost"));
}

TEST_F(FileBytes, AnotherWritersStagingFileIsLeftAlone)
{
    const std::filesystem::path path = Root / "settings.json";
    std::filesystem::path theirs;
    {
        const std::optional<StagedFile> staged = StagedFile::Beside(path);
        ASSERT_TRUE(staged);
        const std::string name = std::filesystem::directory_iterator(Root)->path().filename().string();
        const std::size_t number = name.rfind('-') + 1;
        const std::uint64_t next = std::stoull(name.substr(number)) + 1;
        theirs = Root / (name.substr(0, number) + std::to_string(next) + ".tmp");
    }
    std::ofstream(theirs) << "theirs";

    ASSERT_TRUE(WriteFileText(path, "mine"));
    EXPECT_EQ(Read(path), "mine");
    ASSERT_TRUE(std::filesystem::exists(theirs));
    EXPECT_EQ(Read(theirs), "theirs");
}

TEST_F(FileBytes, AnEmptyWriteLeavesAnEmptyFile)
{
    const std::filesystem::path path = Root / "empty.bin";
    ASSERT_TRUE(WriteFileText(path, "something"));
    ASSERT_TRUE(WriteFileBytes(path, {}));
    std::vector<std::byte> read{ std::byte{ 9 } };
    ASSERT_TRUE(ReadFileBytes(path, read));
    EXPECT_TRUE(read.empty());
}

TEST_F(FileBytes, APrefixReadStopsWhereItsReaderAsksAndAtTheFilesEnd)
{
    const std::filesystem::path path = Root / "chunked.bin";
    ASSERT_TRUE(WriteFileText(path, "0123456789abcdef"));
    std::vector<std::size_t> asked;
    std::vector<std::byte> read;
    ASSERT_TRUE(ReadFilePrefix(path, [&](std::span<const std::byte> sofar) {
        asked.push_back(sofar.size());
        return sofar.size() < 4 ? std::size_t{ 4 } : std::size_t{ 10 };
    }, read));
    EXPECT_EQ(std::string(reinterpret_cast<const char*>(read.data()), read.size()), "0123456789");
    EXPECT_EQ(asked, (std::vector<std::size_t>{ 0, 4, 10 }));

    ASSERT_TRUE(ReadFilePrefix(path, [](std::span<const std::byte>) { return std::size_t{ 1000 }; }, read));
    EXPECT_EQ(read.size(), 16u);
    EXPECT_FALSE(ReadFilePrefix(Root / "missing.bin", [](std::span<const std::byte>) { return std::size_t{ 1 }; }, read));
}

TEST_F(FileBytes, AStagedFileShowsNothingUntilItIsPublished)
{
    const std::filesystem::path path = Root / "large.bin";
    ASSERT_TRUE(WriteFileText(path, "before"));
    {
        std::optional<StagedFile> staged = StagedFile::Beside(path);
        ASSERT_TRUE(staged);
        const std::string part = "in two ";
        EXPECT_TRUE(staged->Append(std::as_bytes(std::span(part))));
        EXPECT_TRUE(staged->Append(std::as_bytes(std::span(part))));
        EXPECT_EQ(Read(path), "before");
        EXPECT_TRUE(staged->Publish());
        EXPECT_EQ(Read(path), "in two in two ");
    }
    EXPECT_EQ(Read(path), "in two in two ");
}

TEST_F(FileBytes, AStagedFileThatIsDroppedLeavesNothing)
{
    const std::filesystem::path path = Root / "large.bin";
    {
        std::optional<StagedFile> staged = StagedFile::Beside(path);
        ASSERT_TRUE(staged);
        const std::optional<StagedFile> moved = std::move(*staged);
        EXPECT_FALSE(std::filesystem::is_empty(Root));
    }
    EXPECT_TRUE(std::filesystem::is_empty(Root));
}
