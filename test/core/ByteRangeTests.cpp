#include <core/io/ByteRange.h>
#include <core/io/FileBytes.h>

#include <gtest/gtest.h>

#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace
{
    std::filesystem::path TestFile() { return std::filesystem::temp_directory_path() / "sencha_byte_range.txt"; }

    std::string ReadText(const IByteRange& range, std::uint64_t offset, std::size_t size)
    {
        std::string text(size, '?');
        EXPECT_TRUE(range.ReadAt(offset, std::as_writable_bytes(std::span(text.data(), text.size()))));
        return text;
    }
}

TEST(FileRange, ReadsFromAnyPlaceInAnyOrder)
{
    ASSERT_TRUE(WriteFileText(TestFile(), "0123456789"));
    const std::shared_ptr<const IByteRange> range = OpenFileRange(TestFile());
    ASSERT_NE(range, nullptr);
    EXPECT_EQ(range->Size(), 10u);
    EXPECT_EQ(ReadText(*range, 7, 3), "789");
    EXPECT_EQ(ReadText(*range, 0, 10), "0123456789");
    EXPECT_EQ(ReadText(*range, 10, 0), "");
}

TEST(FileRange, RefusesToReadPastTheEnd)
{
    ASSERT_TRUE(WriteFileText(TestFile(), "0123456789"));
    const std::shared_ptr<const IByteRange> range = OpenFileRange(TestFile());
    ASSERT_NE(range, nullptr);
    std::vector<std::byte> out(4);
    EXPECT_FALSE(range->ReadAt(7, out));
    EXPECT_FALSE(range->ReadAt(1000, out));
}

TEST(FileRange, IsNothingForWhatIsNotAFile)
{
    EXPECT_EQ(OpenFileRange(TestFile().parent_path() / "sencha_no_such_file"), nullptr);
    EXPECT_EQ(OpenFileRange(TestFile().parent_path()), nullptr);
}

// Windows may refuse to replace a file that is open.
#if !defined(_WIN32)
TEST(FileRange, GoesOnReadingAFileThatWasReplaced)
{
    ASSERT_TRUE(WriteFileText(TestFile(), "first"));
    const std::shared_ptr<const IByteRange> range = OpenFileRange(TestFile());
    ASSERT_NE(range, nullptr);
    ASSERT_TRUE(WriteFileText(TestFile(), "other"));
    EXPECT_EQ(ReadText(*range, 0, 5), "first");
}
#endif

TEST(FileRange, SeveralThreadsReadDifferentPlacesAtOnce)
{
    std::string text;
    for (int i = 0; i < 10000; ++i)
        text += static_cast<char>('a' + i % 26);
    ASSERT_TRUE(WriteFileText(TestFile(), text));
    const std::shared_ptr<const IByteRange> range = OpenFileRange(TestFile());
    ASSERT_NE(range, nullptr);
    std::vector<int> right(4, 0);
    {
        std::vector<std::jthread> threads;
        for (std::size_t reader = 0; reader < right.size(); ++reader)
            threads.emplace_back([&, reader] {
                for (std::size_t i = 0; i < 500; ++i)
                {
                    const std::size_t offset = (reader * 2500 + i * 7) % 9900;
                    right[reader] += ReadText(*range, offset, 100) == text.substr(offset, 100) ? 1 : 0;
                }
            });
    }
    EXPECT_EQ(right, std::vector<int>(4, 500));
}
